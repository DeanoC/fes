// Copyright 2026 FogCast contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "native/atari_st_geometry.hpp"

#include "daemon/protocol.hpp"

#include <algorithm>
#include <cstring>
#include <utility>

#include "daemon/json.hpp"
#include "native/generated/fes_simple_computer.hpp"
#include "native/generated/fes_application.hpp"
#include "native/generated/fes_computer.hpp"
#include "native/ata_disk.hpp"
#include "native/media_data.hpp"
#include "native/pc386_machine.hpp"
#include "native/pcxt_machine.hpp"

namespace mister {
namespace daemon {
namespace {

const std::size_t kMaximumResponseLineBytes = 65536;
const std::size_t kResponseTerminatorBytes = 1;
const std::size_t kMaximumResponsePayloadBytes =
	kMaximumResponseLineBytes - kResponseTerminatorBytes;

Error Invalid(const std::string& message)
{
	return {ErrorCode::invalid_request, message, "request"};
}

const json::Value* Find(const json::Value& object, const char* name)
{
	for (const auto& member : object.object) {
		if (member.first == name) return &member.second;
	}
	return nullptr;
}

bool HasOnly(const json::Value& object, const char* const* names, std::size_t count,
		Error* error)
{
	for (const auto& member : object.object) {
		bool known = false;
		for (std::size_t index = 0; index < count; ++index) {
			if (member.first == names[index]) {
				known = true;
				break;
			}
		}
		if (!known) {
			*error = Invalid("request contains an unknown field");
			return false;
		}
	}
	return true;
}

bool Path(const std::string& value)
{
	return !value.empty() && value.size() <= 4095 && value[0] == '/' &&
		value.find('\0') == std::string::npos;
}

bool PackageID(const std::string& value)
{
	if (value.size() != 64) return false;
	for (unsigned char character : value)
		if (!((character >= '0' && character <= '9') ||
			(character >= 'a' && character <= 'f'))) return false;
	return true;
}

bool StringMember(const json::Value& object, const char* name, const std::string** value,
		Error* error)
{
	const json::Value* member = Find(object, name);
	if (member == nullptr || member->type != json::Type::string) {
		*error = Invalid(std::string("request requires string field: ") + name);
		return false;
	}
	*value = &member->string_value;
	return true;
}

Error ReadROMLinks(const json::Value& value, CoreROMLinks* result)
{
	if (value.type != json::Type::object) return Invalid("rom_links must be an object");
	Error error;
	const char* fields[] = {"sources", "map_sha256", "programmed_sha256", "programmed_size"};
	if (!HasOnly(value, fields, 4, &error)) return error;
	const auto* sources = Find(value, "sources");
	if (!sources || sources->type != json::Type::array || sources->array.size() != 2)
		return Invalid("rom_links requires two sources");
	CoreROMLinks parsed;
	for (std::size_t index = 0; index < 2; ++index) {
		const auto& source = sources->array[index];
		if (source.type != json::Type::object) return Invalid("ROM source must be an object");
		const char* source_fields[] = {"id", "role", "source_sha256", "source_size"};
		if (!HasOnly(source, source_fields, 4, &error)) return error;
		CoreROMSource row;
		const std::string *id = nullptr, *role = nullptr, *digest = nullptr;
		if (!StringMember(source, "id", &id, &error) ||
			!StringMember(source, "role", &role, &error) ||
			!StringMember(source, "source_sha256", &digest, &error)) return error;
		const auto* size = Find(source, "source_size");
		if (id->empty() || id->size() > 96 || id->find('\0') != std::string::npos ||
			*role != (index == 0 ? "firmware" : "cartridge") || !PackageID(*digest) ||
			!size || size->type != json::Type::integer || size->integer_value < 1024 ||
			size->integer_value > 262144 || size->integer_value % 1024 != 0)
			return Invalid("invalid ROM source identity");
		row.id = *id; row.role = *role; row.source_sha256 = *digest;
		row.source_size = static_cast<std::uint64_t>(size->integer_value);
		parsed.sources.push_back(std::move(row));
	}
	if (parsed.sources[0].id == parsed.sources[1].id ||
		parsed.sources[0].source_size + parsed.sources[1].source_size > 262144)
		return Invalid("duplicate ROM source or total over 256 KiB");
	const std::string *map = nullptr, *programmed = nullptr;
	if (!StringMember(value, "map_sha256", &map, &error) ||
		!StringMember(value, "programmed_sha256", &programmed, &error)) return error;
	const auto* size = Find(value, "programmed_size");
	if (!PackageID(*map) || !PackageID(*programmed) || !size ||
		size->type != json::Type::integer || size->integer_value < 1 ||
		size->integer_value > 33554432) return Invalid("invalid ROM programmed identity");
	parsed.map_sha256 = *map; parsed.programmed_sha256 = *programmed;
	parsed.programmed_size = static_cast<std::uint64_t>(size->integer_value);
	*result = std::move(parsed);
	return {};
}

bool Generation(const json::Value* value, std::uint64_t* output)
{
	if (value != nullptr && value->type == json::Type::integer && value->integer_value > 0) {
		*output = static_cast<std::uint64_t>(value->integer_value);
		return true;
	}
	if (value != nullptr && value->type == json::Type::unsigned_integer) {
		*output = value->unsigned_value;
		return true;
	}
	return false;
}

bool BoundedInteger(const json::Value* value, std::int64_t minimum, std::int64_t maximum)
{
	return value != nullptr && value->type == json::Type::integer &&
		value->integer_value >= minimum && value->integer_value <= maximum;
}

// [[x,y,w,h],...]: 1..16 regions inside the frame.
Error ReadMenuRects(const json::Value& value,std::vector<MenuRect>* output)
{
 if(value.type!=json::Type::array||value.array.empty()||value.array.size()>kMenuWrittenMaxRects)
  return Invalid("menu written regions are 1 to 16 rects");
 const std::int64_t width=native::generated::FesApplicationMenuWidth,height=native::generated::FesApplicationMenuHeight;
 std::vector<MenuRect> rects;
 for(const auto& rect:value.array) {
  if(rect.type!=json::Type::array||rect.array.size()!=4)return Invalid("menu rect is [x,y,w,h]");
  std::int64_t v[4];
  for(int i=0;i<4;++i){if(rect.array[i].type!=json::Type::integer)return Invalid("menu rect is [x,y,w,h]");v[i]=rect.array[i].integer_value;}
  if(v[0]<0||v[1]<0||v[2]<1||v[3]<1||v[0]+v[2]>width||v[1]+v[3]>height)return Invalid("menu rect is outside the frame");
  rects.push_back({std::uint16_t(v[0]),std::uint16_t(v[1]),std::uint16_t(v[2]),std::uint16_t(v[3])});
 }
 *output=std::move(rects);return {};
}

// {"first":f,"count":n}: n commands from f, inside the list region.
Error ReadMenuList(const json::Value& value,MenuDraw* output)
{
 const char* const fields[]={"first","count"};Error error;
 if(value.type!=json::Type::object||!HasOnly(value,fields,2,&error))return Invalid("menu list is {first,count}");
 const std::int64_t commands=native::generated::FesApplicationMenuBlitCommandCount;
 const auto* first=Find(value,"first");const auto* count=Find(value,"count");
 if(!BoundedInteger(first,0,commands-1)||!BoundedInteger(count,1,commands-first->integer_value))
  return Invalid("menu list is outside the list region");
 output->blit=true;output->first=std::uint32_t(first->integer_value);output->count=std::uint32_t(count->integer_value);
 return {};
}

// [[offset,bytes],...]: 1..16 window byte ranges inside the texture heap.
Error ReadMenuSpans(const json::Value& value,std::vector<MenuSpan>* output)
{
 if(value.type!=json::Type::array||value.array.empty()||value.array.size()>kMenuUploadedMaxSpans)
  return Invalid("menu uploads are 1 to 16 spans");
 const std::int64_t heap=native::generated::FesApplicationMenuBlitHeapOffset,end=heap+native::generated::FesApplicationMenuBlitHeapBytes;
 std::vector<MenuSpan> spans;
 for(const auto& span:value.array) {
  if(span.type!=json::Type::array||span.array.size()!=2||span.array[0].type!=json::Type::integer||
   span.array[1].type!=json::Type::integer)return Invalid("menu upload is [offset,bytes]");
  const std::int64_t offset=span.array[0].integer_value,bytes=span.array[1].integer_value;
  if(offset<heap||offset>=end||bytes<1||bytes>end-offset)return Invalid("menu upload is outside the texture heap");
  spans.push_back({std::uint32_t(offset),std::uint32_t(bytes)});
 }
 *output=std::move(spans);return {};
}

// Static selections use the existing composed-core operation with a distinct
// two-image tuple. No linked payload path or live reconfiguration is accepted.
Error ReadStaticComposition(const json::Value& root, const std::string& package_id,
    CoreCompositionRequest* result)
{
    Error error;
    const auto* tuple=Find(root,"composition");
    const char* const fields[]={"composition_id","package_id","base_sha256","base_size",
        "persona_sha256","persona_size","control_build_id","hardware_id","expansion_id"};
    if (!tuple || tuple->type!=json::Type::object || !HasOnly(*tuple,fields,9,&error))
        return Invalid("invalid static composition tuple");
    auto& selected=result->static_selection;
    auto& c=selected.composition;
    std::string* strings[]={&c.id,&c.package_id,&c.base_sha256,&c.persona_sha256,&c.control_build_id};
    const char* keys[]={"composition_id","package_id","base_sha256","persona_sha256","control_build_id"};
    for (unsigned i=0;i<5;++i) {
        const std::string* value=nullptr;
        if (!StringMember(*tuple,keys[i],&value,&error)) return error;
        if (i==4 ? (value->size()!=32 || !PackageID(*value+*value) || *value==std::string(32,'0')) : !PackageID(*value))
            return Invalid("invalid static composition identity");
        *strings[i]=*value;
    }
    const auto* base_size=Find(*tuple,"base_size");
    const auto* persona_size=Find(*tuple,"persona_size");
    const auto* hardware_id=Find(*tuple,"hardware_id");
    if (!BoundedInteger(base_size,1,32*1024*1024) || !BoundedInteger(persona_size,1,32*1024*1024) ||
        !BoundedInteger(hardware_id,0,0xffffffffLL) ||
        (hardware_id->integer_value!=0xc001a001LL && hardware_id->integer_value!=0xc002b002LL) || c.package_id!=package_id)
        return Invalid("invalid static composition size, persona or package binding");
    c.base_size=base_size->integer_value;c.persona_size=persona_size->integer_value;
    c.hardware_id=static_cast<std::uint32_t>(hardware_id->integer_value);
    const auto* expansion=Find(*tuple,"expansion_id");
    const auto* path=Find(root,"expansion_path");
    if ((expansion!=nullptr)!=(path!=nullptr)) return Invalid("static expansion identity and path must occur together");
    if (expansion) {
        if (expansion->type!=json::Type::string || !PackageID(expansion->string_value) ||
            path->type!=json::Type::string || !Path(path->string_value))
            return Invalid("invalid selected static expansion");
        c.expansion_id=expansion->string_value;selected.expansion_path=path->string_value;
    } else if (c.hardware_id!=0xc001a001u) return Invalid("default static selection must be the empty persona");
    result->has_static_selection=true;
    return {};
}

// Closed video/CPU role list, shared by parts inspection and ROM activation.
Error ReadPartsComposition(const json::Value& root, const std::string& package_id,
    CoreCompositionRequest* result)
{
    Error error;
    const std::string* payload = nullptr;
    if (!StringMember(root,"payload_path",&payload,&error) || !Path(*payload)) {
        return Invalid("invalid parts payload path");
    }
	const auto* parts = Find(root, "parts");
	const auto* tuple = Find(root, "composition");
	if (!parts || parts->type != json::Type::array || parts->array.empty() ||
		parts->array.size() > 2 || !tuple || tuple->type != json::Type::object)
		return Invalid("parts need a bounded role list and composition");
	const char* const tuple_fields[] = {"composition_id", "package_id", "layout",
		"parts", "shell_sha256", "payload_sha256", "payload_size"};
	if (!HasOnly(*tuple, tuple_fields, 7, &error)) return error;
	auto& composition = result->composition;
	const char* const hashes[] = {"composition_id", "package_id", "shell_sha256", "payload_sha256"};
	std::string* outputs[] = {&composition.id, &composition.package_id,
		&composition.shell_sha256, &composition.payload_sha256};
	for (unsigned i = 0; i < 4; ++i) {
		const std::string* value = nullptr;
		if (!StringMember(*tuple, hashes[i], &value, &error)) return error;
		if (!PackageID(*value)) return Invalid("parts identities must be lowercase SHA-256");
		*outputs[i] = *value;
	}
	const std::string* layout = nullptr;
	if (!StringMember(*tuple, "layout", &layout, &error)) return error;
	composition.layout = *layout;
	const auto* selections = Find(*tuple, "parts");
	const auto* size = Find(*tuple, "payload_size");
	if ((composition.layout != "fes.coleco-video.parts/1" &&
		 composition.layout != "fes.coleco-native-video.parts/1" &&
		 composition.layout != "fes.atari-st-video.parts/1") || composition.package_id != package_id ||
		!BoundedInteger(size, 40408, 32 * 1024 * 1024) || !selections ||
		selections->type != json::Type::array || selections->array.size() != parts->array.size())
		return Invalid("invalid parts layout, size or package binding");
	composition.payload_size = static_cast<std::uint64_t>(size->integer_value);
	std::string previous;
	bool video = false;
	for (std::size_t i = 0; i < parts->array.size(); ++i) {
		const auto& part = parts->array[i];
		const auto& selection = selections->array[i];
		const char* const part_fields[] = {"role", "path"};
		const char* const selection_fields[] = {"role", "part_id"};
		if (part.type != json::Type::object || selection.type != json::Type::object ||
			!HasOnly(part, part_fields, 2, &error) || !HasOnly(selection, selection_fields, 2, &error))
			return Invalid("invalid parts entry");
		const std::string *role = nullptr, *part_path = nullptr, *selected_role = nullptr, *part_id = nullptr;
		if (!StringMember(part, "role", &role, &error) ||
			!StringMember(part, "path", &part_path, &error) ||
			!StringMember(selection, "role", &selected_role, &error) ||
			!StringMember(selection, "part_id", &part_id, &error)) return error;
		if ((*role != "expansion" && *role != "video") || *role <= previous ||
			*role != *selected_role || !Path(*part_path) || !PackageID(*part_id))
			return Invalid("parts roles must ascend and match their paths");
		previous = *role;
		video |= *role == "video";
		result->parts.push_back({*role, *part_path});
		composition.parts.push_back({*role, *part_id});
	}
	if (!video) return Invalid("developer parts require video");
    result->payload_path = *payload;
    return {};
}

// Multi-slot composition: one {"slot","path"} per requested card, ascending,
// bound to the slot tuple {"slot","expansion_id"} in the same order.
Error ReadSlotComposition(const json::Value& root, const std::string& package_id,
	CoreCompositionRequest* result)
{
	Error error;
	const std::string* payload = nullptr;
	if (!StringMember(root, "payload_path", &payload, &error)) return error;
	if (!Path(*payload)) return Invalid("invalid composition paths or package identity");
	const auto* list = Find(root, "expansions");
	if (list == nullptr || list->type != json::Type::array || list->array.empty() ||
		list->array.size() > 7)
		return Invalid("expansions must list one to seven slots");
	CoreCompositionRequest parsed;
	parsed.payload_path = *payload;
	std::int64_t previous = 0;
	for (const auto& entry : list->array) {
		if (entry.type != json::Type::object) return Invalid("expansion slot must be an object");
		const char* const fields[] = {"slot", "path"};
		if (!HasOnly(entry, fields, 2, &error)) return error;
		const std::string* path = nullptr;
		if (!StringMember(entry, "path", &path, &error)) return error;
		const auto* slot = Find(entry, "slot");
		if (!BoundedInteger(slot, previous + 1, 7) || !Path(*path))
			return Invalid("expansion slots must ascend within 1..7 with absolute paths");
		previous = slot->integer_value;
		parsed.expansions.push_back({static_cast<std::uint8_t>(slot->integer_value), *path});
	}
	const auto* tuple = Find(root, "composition");
	if (tuple == nullptr || tuple->type != json::Type::object)
		return Invalid("composition must be an object");
	const char* const tuple_fields[] = {"composition_id", "package_id", "expansions",
		"shell_sha256", "payload_sha256", "payload_size"};
	if (!HasOnly(*tuple, tuple_fields, 6, &error)) return error;
	auto& composition = parsed.composition;
	const char* const identities[] = {"composition_id", "package_id", "shell_sha256",
		"payload_sha256"};
	std::string* destinations[] = {&composition.id, &composition.package_id,
		&composition.shell_sha256, &composition.payload_sha256};
	for (unsigned index = 0; index < 4; ++index) {
		const std::string* value = nullptr;
		if (!StringMember(*tuple, identities[index], &value, &error)) return error;
		if (!PackageID(*value)) return Invalid("composition identities must be lowercase SHA-256");
		*destinations[index] = *value;
	}
	const auto* slots = Find(*tuple, "expansions");
	if (slots == nullptr || slots->type != json::Type::array ||
		slots->array.size() != parsed.expansions.size())
		return Invalid("composition expansions must match the requested slots");
	for (std::size_t index = 0; index < slots->array.size(); ++index) {
		const auto& entry = slots->array[index];
		if (entry.type != json::Type::object)
			return Invalid("composition expansion must be an object");
		const char* const fields[] = {"slot", "expansion_id"};
		if (!HasOnly(entry, fields, 2, &error)) return error;
		const std::string* expansion = nullptr;
		if (!StringMember(entry, "expansion_id", &expansion, &error)) return error;
		const auto* slot = Find(entry, "slot");
		const std::uint8_t requested = parsed.expansions[index].slot;
		if (!BoundedInteger(slot, requested, requested) || !PackageID(*expansion))
			return Invalid("composition expansions must match the requested slots");
		composition.expansions.push_back({requested, *expansion});
	}
	const auto* size = Find(*tuple, "payload_size");
	if (!BoundedInteger(size, 40408, 32 * 1024 * 1024) || composition.package_id != package_id)
		return Invalid("invalid composition size or package binding");
	composition.payload_size = static_cast<std::uint64_t>(size->integer_value);
	*result = std::move(parsed);
	return {};
}

class BoundedOutput {
public:
	explicit BoundedOutput(std::size_t maximum)
		: maximum_(maximum), overflow_(false), output_() {}

	void Append(const char* value)
	{
		Append(value, std::strlen(value));
	}

	void Append(const std::string& value)
	{
		Append(value.data(), value.size());
	}

	void Append(char value) { Append(&value, 1); }
	bool ok() const { return !overflow_; }
	std::string Take() { return std::move(output_); }

private:
	void Append(const char* value, std::size_t size)
	{
		if (overflow_) return;
		if (size > maximum_ - output_.size()) {
			overflow_ = true;
			return;
		}
		output_.append(value, size);
	}

	const std::size_t maximum_;
	bool overflow_;
	std::string output_;
};

void AppendQuoted(BoundedOutput* output, const std::string& value)
{
	output->Append('"');
	static const char hex[] = "0123456789abcdef";
	for (unsigned char character : value) {
		if (!output->ok()) return;
		switch (character) {
		case '"': output->Append("\\\""); break;
		case '\\': output->Append("\\\\"); break;
		case '\b': output->Append("\\b"); break;
		case '\f': output->Append("\\f"); break;
		case '\n': output->Append("\\n"); break;
		case '\r': output->Append("\\r"); break;
		case '\t': output->Append("\\t"); break;
		default:
			if (character < 0x20) {
				output->Append("\\u00");
				output->Append(hex[(character >> 4) & 0x0f]);
				output->Append(hex[character & 0x0f]);
			} else {
				output->Append(static_cast<char>(character));
			}
		}
	}
	output->Append('"');
}

void AppendIdentity(BoundedOutput* output, const std::string& value)
{
	if (value.empty()) output->Append("null");
	else AppendQuoted(output, value);
}

void AppendContract(BoundedOutput* output, const VersionedContract& contract)
{
	output->Append("{\"id\":");
	AppendQuoted(output, contract.id);
	output->Append(",\"major\":");
	output->Append(std::to_string(contract.major));
	output->Append(",\"minor\":");
	output->Append(std::to_string(contract.minor));
	output->Append("}");
}

void AppendSupportedInterface(BoundedOutput* output,
	const SupportedInterface& interface)
{
	output->Append("{\"id\":");
	AppendQuoted(output, interface.id);
	output->Append(",\"major\":");
	output->Append(std::to_string(interface.major));
	output->Append(",\"minor\":");
	output->Append(std::to_string(interface.minor));
	output->Append("}");
}

void AppendDescriptor(BoundedOutput* output, const CoreDescriptor& descriptor)
{
	output->Append("{\"format\":");
	output->Append(std::to_string(descriptor.format));
	output->Append(",\"core\":{\"id\":");
	AppendQuoted(output, descriptor.core.id);
	output->Append(",\"name\":");
	AppendQuoted(output, descriptor.core.name);
	output->Append(",\"description\":");
	AppendQuoted(output, descriptor.core.description);
	output->Append(",\"version\":");
	AppendQuoted(output, descriptor.core.version);
	if (!descriptor.core.system.empty()) {
		output->Append(",\"system\":");
		AppendQuoted(output, descriptor.core.system);
	}
	output->Append("},\"target\":{\"platform\":");
	AppendQuoted(output, descriptor.target.platform);
	output->Append(",\"device\":");
	AppendQuoted(output, descriptor.target.device);
	output->Append(",\"programming_profile\":");
	AppendQuoted(output, descriptor.target.programming_profile);
	output->Append("},\"payload\":{\"file\":");
	AppendQuoted(output, descriptor.payload.file);
	output->Append(",\"size\":");
	output->Append(std::to_string(descriptor.payload.size));
	output->Append(",\"sha256\":");
	AppendQuoted(output, descriptor.payload.sha256);
	output->Append("}");
	if (descriptor.format == 3) {
		output->Append(",\"rom\":{\"id\":");
		AppendQuoted(output, descriptor.rom.id);
		output->Append(",\"role\":");
		AppendQuoted(output, descriptor.rom.role);
		output->Append(",\"source_size\":");
		output->Append(std::to_string(descriptor.rom.source_size));
		output->Append(",\"file\":");
		AppendQuoted(output, descriptor.rom.file);
		output->Append(",\"size\":");
		output->Append(std::to_string(descriptor.rom.size));
		output->Append(",\"sha256\":");
		AppendQuoted(output, descriptor.rom.sha256);
		output->Append("}");
	}
	if (descriptor.format == 4) {
		output->Append(",\"roms\":[");
		for (std::size_t i = 0; i < descriptor.roms.size(); ++i) {
			if (i != 0) output->Append(',');
			const auto& source = descriptor.roms[i];
			output->Append("{\"id\":"); AppendQuoted(output, source.id);
			output->Append(",\"role\":"); AppendQuoted(output, source.role);
			output->Append(",\"source_size\":"); output->Append(std::to_string(source.source_size));
			output->Append(",\"source_offset\":"); output->Append(std::to_string(source.source_offset));
			output->Append("}");
		}
		output->Append("],\"rom_map\":{\"file\":"); AppendQuoted(output, descriptor.rom_map.file);
		output->Append(",\"size\":"); output->Append(std::to_string(descriptor.rom_map.size));
		output->Append(",\"sha256\":"); AppendQuoted(output, descriptor.rom_map.sha256);
		output->Append("}");
	}
	if (descriptor.format == 5) {
		const auto& s = descriptor.static_expansion;
		output->Append(",\"static_expansion\":{\"file\":"); AppendQuoted(output, s.file);
		output->Append(",\"size\":"); output->Append(std::to_string(s.size));
		output->Append(",\"sha256\":"); AppendQuoted(output, s.sha256);
		output->Append(",\"control_build_id\":"); AppendQuoted(output, s.control_build_id);
		output->Append(",\"hardware_id\":"); output->Append(std::to_string(s.hardware_id));
		output->Append(",\"root_qdb_sha256\":"); AppendQuoted(output, s.root_qdb_sha256);
		output->Append(",\"interface_sha256\":"); AppendQuoted(output, s.interface_sha256);
		output->Append(",\"clock_reset_sha256\":"); AppendQuoted(output, s.clock_reset_sha256);
		output->Append(",\"pof0_hash\":"); AppendQuoted(output, s.pof0_hash);
		output->Append("}");
	}
	output->Append(",\"abi\":");
	AppendContract(output, descriptor.abi);
	output->Append(",\"interfaces\":[");
	for (std::size_t index = 0; index < descriptor.interfaces.size(); ++index) {
		if (index != 0) output->Append(',');
		const CoreInterface& interface = descriptor.interfaces[index];
		output->Append("{\"id\":");
		AppendQuoted(output, interface.id);
		output->Append(",\"major\":");
		output->Append(std::to_string(interface.major));
		output->Append(",\"minor\":");
		output->Append(std::to_string(interface.minor));
		output->Append(",\"required\":");
		output->Append(interface.required ? "true" : "false");
		output->Append("}");
	}
	output->Append("],\"build\":{\"id\":");
	AppendQuoted(output, descriptor.build.id);
	output->Append(",\"repository\":");
	AppendQuoted(output, descriptor.build.repository);
	output->Append(",\"revision\":");
	AppendQuoted(output, descriptor.build.revision);
	output->Append(",\"recipe_sha256\":");
	AppendQuoted(output, descriptor.build.recipe_sha256);
	output->Append(",\"toolchain\":");
	AppendQuoted(output, descriptor.build.toolchain);
	output->Append("}}");
}

void AppendError(BoundedOutput* output, const Error& error)
{
	if (error.ok()) {
		output->Append("null");
		return;
	}
	output->Append("{\"code\":");
	AppendQuoted(output, ErrorCodeName(error.code));
	output->Append(",\"message\":");
	AppendQuoted(output, error.message);
	{
		output->Append(",\"phase\":");
		AppendQuoted(output, error.phase.empty() ? "lifecycle" : error.phase);
		if (!error.expected.empty()) {
			output->Append(",\"expected\":");
			AppendQuoted(output, error.expected);
		}
		if (!error.observed.empty()) {
			output->Append(",\"observed\":");
			AppendQuoted(output, error.observed);
		}
	}
	output->Append("}");
}

bool TryEncodeV2Response(bool ok, const Status& status, const std::string& version,
	const CorePackageInspection* inspection, const CoreData* core_data, const MenuFrameReply* menu_frame,
	const MediaDataInspection* media_data, std::string* response)
{
	if (!status.active_package.composition.id.empty() && !status.active_package.static_composition.id.empty()) return false;
	BoundedOutput output(kMaximumResponsePayloadBytes);
	output.Append("{\"protocol\":2,\"ok\":");
	output.Append(ok ? "true" : "false");
	output.Append(",\"state\":");
	AppendQuoted(&output, StateName(status.state));
	output.Append(",\"execution\":");
	AppendQuoted(&output, ExecutionName(status.execution));
	output.Append(",\"system\":");
	AppendIdentity(&output, status.system);
	output.Append(",\"core\":");
	AppendIdentity(&output, status.core);
	output.Append(",\"error\":");
	AppendError(&output, status.error);
	output.Append(",\"version\":");
	AppendQuoted(&output, version);
	output.Append(",\"capabilities\":{\"programming_profiles\":[");
	for (std::size_t index = 0;
		index < status.capabilities.programming_profiles.size(); ++index) {
		if (index != 0) output.Append(',');
		AppendQuoted(&output, status.capabilities.programming_profiles[index]);
	}
	output.Append("],\"abis\":[");
	for (std::size_t index = 0; index < status.capabilities.abis.size(); ++index) {
		if (index != 0) output.Append(',');
		const SupportedABI& abi = status.capabilities.abis[index];
		output.Append("{\"id\":");
		AppendQuoted(&output, abi.id);
		output.Append(",\"major\":");
		output.Append(std::to_string(abi.major));
		output.Append(",\"minor\":");
		output.Append(std::to_string(abi.minor));
		output.Append(",\"interfaces\":[");
		for (std::size_t interface = 0; interface < abi.interfaces.size(); ++interface) {
			if (interface != 0) output.Append(',');
			AppendSupportedInterface(&output, abi.interfaces[interface]);
		}
		output.Append("]}");
	}
	output.Append("],\"active_interfaces\":[");
	for (std::size_t index = 0;
		index < status.capabilities.active_interfaces.size(); ++index) {
		if (index != 0) output.Append(',');
		AppendSupportedInterface(&output,
			status.capabilities.active_interfaces[index]);
	}
	output.Append("]");
	if (status.capabilities.rom_linking != 0) {
		output.Append(",\"rom_linking\":");
		output.Append(std::to_string(status.capabilities.rom_linking));
	}
	const auto& media = status.capabilities.media_stream;
	if (!media.interface.id.empty() && status.generation != 0 &&
		!status.active_package.package_id.empty()) {
		output.Append(",\"media_stream\":{\"interface\":");
		AppendSupportedInterface(&output, media.interface);
		output.Append(",\"min_bytes\":");
		output.Append(std::to_string(media.min_bytes));
		output.Append(",\"max_bytes\":");
		output.Append(std::to_string(media.max_bytes));
		output.Append(",\"chunk_bytes\":");
		output.Append(std::to_string(media.chunk_bytes));
		output.Append("}");
	}
	// Present for every active fes.computer generation, empty without media.
	if (status.generation != 0 && !status.active_package.package_id.empty() &&
		status.active_package.descriptor.abi.id == native::generated::FesComputerABIID) {
		output.Append(",\"media_units\":[");
		for (std::size_t index = 0; index < status.capabilities.media_units.size(); ++index) {
			const MediaUnitCapability& unit = status.capabilities.media_units[index];
			if (index != 0) output.Append(',');
			output.Append("{\"unit\":");
			output.Append(std::to_string(unit.unit));
			output.Append(",\"interface\":");
			AppendSupportedInterface(&output, unit.interface);
			output.Append(",\"min_bytes\":");
			output.Append(std::to_string(unit.min_bytes));
			output.Append(",\"max_bytes\":");
			output.Append(std::to_string(unit.max_bytes));
			output.Append(",\"chunk_bytes\":");
			output.Append(std::to_string(unit.chunk_bytes));
			output.Append(",\"state\":");
			AppendQuoted(&output, MediaUnitStateName(unit.state));
			if (!unit.saveable) output.Append(",\"saveable\":false");
            if(unit.persistence_mode=="persistent") {
                output.Append(",\"persistence\":{\"mode\":\"persistent\",\"game_id\":"); AppendQuoted(&output,unit.game_id);
                output.Append(",\"base_media_id\":"); AppendQuoted(&output,unit.base_media_id);
                output.Append(",\"revision\":"); AppendQuoted(&output,unit.revision); output.Append("}");
            }
			output.Append("}");
		}
		output.Append("]");
	}
	output.Append("},\"active_package\":");
	if (status.active_package.package_id.empty()) {
		output.Append("null");
	} else {
		output.Append("{\"package_id\":");
		AppendQuoted(&output, status.active_package.package_id);
		output.Append(",\"descriptor\":");
		AppendDescriptor(&output, status.active_package.descriptor);
		const auto& link=status.active_package.rom_link;
		if (!link.rom_id.empty()) {
			output.Append(",\"rom_link\":{\"rom_id\":"); AppendQuoted(&output,link.rom_id);
			output.Append(",\"map_sha256\":"); AppendQuoted(&output,link.map_sha256);
			output.Append(",\"source_sha256\":"); AppendQuoted(&output,link.source_sha256);
			output.Append(",\"source_size\":"); output.Append(std::to_string(link.source_size));
			output.Append(",\"programmed_sha256\":"); AppendQuoted(&output,link.programmed_sha256);
			output.Append(",\"programmed_size\":"); output.Append(std::to_string(link.programmed_size));
			output.Append("}");
		}
		const auto& links = status.active_package.rom_links;
		if (!links.sources.empty()) {
			output.Append(",\"rom_links\":{\"sources\":[");
			for (std::size_t i = 0; i < links.sources.size(); ++i) {
				if (i != 0) output.Append(',');
				const auto& source = links.sources[i];
				output.Append("{\"id\":"); AppendQuoted(&output, source.id);
				output.Append(",\"role\":"); AppendQuoted(&output, source.role);
				output.Append(",\"source_sha256\":"); AppendQuoted(&output, source.source_sha256);
				output.Append(",\"source_size\":"); output.Append(std::to_string(source.source_size));
				output.Append("}");
			}
			output.Append("],\"map_sha256\":"); AppendQuoted(&output, links.map_sha256);
			output.Append(",\"programmed_sha256\":"); AppendQuoted(&output, links.programmed_sha256);
			output.Append(",\"programmed_size\":"); output.Append(std::to_string(links.programmed_size));
			output.Append("}");
		}
		const auto& static_composition=status.active_package.static_composition;
        if (!static_composition.id.empty()) {
            const auto& c=static_composition;
            output.Append(",\"composition\":{\"composition_id\":");AppendQuoted(&output,c.id);
            output.Append(",\"package_id\":");AppendQuoted(&output,c.package_id);
            if (!c.expansion_id.empty()) {output.Append(",\"expansion_id\":");AppendQuoted(&output,c.expansion_id);}
            output.Append(",\"base_sha256\":");AppendQuoted(&output,c.base_sha256);
            output.Append(",\"base_size\":");output.Append(std::to_string(c.base_size));
            output.Append(",\"persona_sha256\":");AppendQuoted(&output,c.persona_sha256);
            output.Append(",\"persona_size\":");output.Append(std::to_string(c.persona_size));
            output.Append(",\"control_build_id\":");AppendQuoted(&output,c.control_build_id);
            output.Append(",\"hardware_id\":");output.Append(std::to_string(c.hardware_id));output.Append("}");
        }
		const auto& composition=status.active_package.composition;
		if (!composition.id.empty() && static_composition.id.empty()) {
			output.Append(",\"composition\":");
			output.Append("{\"composition_id\":");AppendQuoted(&output,composition.id);
			output.Append(",\"package_id\":");AppendQuoted(&output,composition.package_id);
			if (!composition.parts.empty()) {
				output.Append(",\"layout\":");
				AppendQuoted(&output, composition.layout);
				output.Append(",\"parts\":[");
				for (std::size_t i = 0; i < composition.parts.size(); ++i) {
					if (i != 0) output.Append(',');
					output.Append("{\"role\":");
					AppendQuoted(&output, composition.parts[i].role);
					output.Append(",\"part_id\":");
					AppendQuoted(&output, composition.parts[i].part_id);
					output.Append("}");
				}
				output.Append("]");
			} else if (composition.expansions.empty()) {
				output.Append(",\"expansion_id\":");AppendQuoted(&output,composition.expansion_id);
			} else {
				output.Append(",\"expansions\":[");
				for (std::size_t i = 0; i < composition.expansions.size(); ++i) {
					if (i != 0) output.Append(',');
					output.Append("{\"slot\":");
					output.Append(std::to_string(composition.expansions[i].slot));
					output.Append(",\"expansion_id\":");
					AppendQuoted(&output, composition.expansions[i].expansion_id);
					output.Append("}");
				}
				output.Append("]");
			}
			output.Append(",\"shell_sha256\":");AppendQuoted(&output,composition.shell_sha256);
			output.Append(",\"payload_sha256\":");AppendQuoted(&output,composition.payload_sha256);
			output.Append(",\"payload_size\":");output.Append(std::to_string(composition.payload_size));
			output.Append("}");
		}
		output.Append(",\"persistence_mode\":");
		AppendQuoted(&output, status.core_data.mode);
		output.Append(",\"observed\":{\"abi\":");
		if (status.active_package.observed.abi.id.empty()) output.Append("null");
		else AppendContract(&output, status.active_package.observed.abi);
		output.Append(",\"build_id\":");
		AppendIdentity(&output, status.active_package.observed.build_id);
		output.Append("}}");
	}
 if(status.menu_display.available||!status.menu_display.package_id.empty()||!status.menu_display.error.ok()) {
  const auto& menu=status.menu_display;const auto& geometry=menu.geometry;
  output.Append(",\"menu_display\":{\"available\":");output.Append(menu.available?"true":"false");
  output.Append(",\"package_id\":");AppendIdentity(&output,menu.package_id);
  if(menu.session) {
   output.Append(",\"session\":true,\"core_generation\":");output.Append(std::to_string(menu.core_generation));
   output.Append(",\"focus\":");output.Append(menu.launcher_focus?"\"launcher\"":"\"machine\"");
   const auto& picture=menu.picture;
   output.Append(",\"picture\":[");output.Append(std::to_string(picture.x));output.Append(",");
   output.Append(std::to_string(picture.y));output.Append(",");output.Append(std::to_string(picture.w));
   output.Append(",");output.Append(std::to_string(picture.h));output.Append("]");
  }
  output.Append(",\"generation\":");output.Append(std::to_string(menu.generation));
  output.Append(",\"width\":");output.Append(std::to_string(geometry.width));
  output.Append(",\"height\":");output.Append(std::to_string(geometry.height));
  output.Append(",\"stride\":");output.Append(std::to_string(geometry.stride));
  output.Append(",\"byte_count\":");output.Append(std::to_string(geometry.frame_bytes));
  output.Append(",\"slot_bytes\":");output.Append(std::to_string(geometry.slot_bytes));
  output.Append(",\"slots\":");output.Append(std::to_string(native::generated::FesApplicationMenuSlotCount));
  output.Append(",\"format\":\"bgrx8888\",\"displayed_sequence\":");output.Append(std::to_string(menu.displayed_sequence));
  if(menu.frame_mapping)output.Append(",\"frame_mapping\":true");
  // What the display and transmitter reported the last time they were read,
  // present only once a health check has measured them. A client that does
  // not know the member leaves it alone; a client that does must not accept
  // an unchanged frame while it says scanout is gone.
  if(menu.live.read) {
   const auto& live=menu.live;
   output.Append(",\"live\":{\"enabled\":");output.Append(live.enabled?"true":"false");
   output.Append(",\"faulted\":");output.Append(live.faulted?"true":"false");
   output.Append(",\"quiesced\":");output.Append(live.quiesced?"true":"false");
   // A sample of the register, for logs and diagnostics. It is not what a
   // client compares against the sequence its own present returned: this
   // was read when the check ran, the present happened afterwards, and the
   // two instants disagree by design. "scanout_frame" is the comparison.
   output.Append(",\"displayed_sequence\":");output.Append(std::to_string(live.displayed_sequence));
   // The runtime's own verdict on whether scanout is showing the committed
   // frame, made where both numbers are read together. "unknown" means no
   // measurement describes the frame now on the wire, which a present makes
   // true until the next check; only "mismatched" is a loss.
   output.Append(",\"scanout_frame\":\"");output.Append(MenuScanoutFrameName(live.scanout_frame));
   output.Append("\"");
   // The absolute hardware counter, not the per-present delta that the
   // sibling "underflows" carries, so it takes its own name.
   output.Append(",\"underflows_total\":");output.Append(std::to_string(live.underflows_total));
   // Not a register read but the runtime's own verdict on it: this loss gets
   // no further reactivation, either because one already ran for it and did
   // not clear it or because the bounded budget is spent. A client that
   // presents to force recovery only spends from the present path the budget
   // this policy kept, and must not read "available" as a picture either.
   output.Append(",\"recovery_abandoned\":");output.Append(live.recovery_abandoned?"true":"false");
   // The transmitter reads succeed or fail together, so they are one
   // object: a client cannot see two of the four and guess at the rest.
   if(live.link) {
    output.Append(",\"transmitter\":{\"hot_plug\":");output.Append(live.hot_plug?"true":"false");
    output.Append(",\"rx_sense\":");output.Append(live.rx_sense?"true":"false");
    output.Append(",\"pll_lock\":");output.Append(live.pll_lock?"true":"false");
    output.Append(",\"vic\":");output.Append(std::to_string(live.vic));
    output.Append("}");
   }
   output.Append("}");
  }
  output.Append(",\"underflows\":");output.Append(std::to_string(menu.underflows));
  output.Append(",\"error\":");AppendError(&output,menu.error);output.Append("}");
 }
 if(menu_frame) {
  using Kind=MenuFrameReply::Kind;
  output.Append(",\"menu_frame\":{\"generation\":");output.Append(std::to_string(menu_frame->generation));
  if(menu_frame->kind==Kind::granted) {
   output.Append(",\"format\":\"bgrx8888\",\"slots\":");output.Append(std::to_string(native::generated::FesApplicationMenuSlotCount));
   output.Append(",\"slot_bytes\":");output.Append(std::to_string(native::generated::FesApplicationMenuSlotBytes));
   if(menu_frame->frame_mapping)output.Append(",\"frame_mapping\":true");
   if(menu_frame->blitter) {
    output.Append(",\"blitter\":{\"minor\":");output.Append(std::to_string(menu_frame->blitter_minor));
    output.Append(",\"list_offset\":");output.Append(std::to_string(native::generated::FesApplicationMenuBlitListOffset));
    output.Append(",\"commands\":");output.Append(std::to_string(native::generated::FesApplicationMenuBlitCommandCount));
    output.Append(",\"command_bytes\":");output.Append(std::to_string(native::generated::FesApplicationMenuBlitCommandBytes));
    output.Append(",\"heap_offset\":");output.Append(std::to_string(native::generated::FesApplicationMenuBlitHeapOffset));
    output.Append(",\"heap_bytes\":");output.Append(std::to_string(native::generated::FesApplicationMenuBlitHeapBytes));
    output.Append("}");
   }
  } else {
   output.Append(",\"slot\":");output.Append(std::to_string(menu_frame->slot));
   if(menu_frame->kind==Kind::prepared) {
    output.Append(",\"preparation\":");output.Append(std::to_string(menu_frame->preparation));
   }
  }
  if(menu_frame->kind==Kind::presented) {
   output.Append(",\"displayed_sequence\":");output.Append(std::to_string(menu_frame->displayed_sequence));
   output.Append(",\"underflows\":");output.Append(std::to_string(menu_frame->underflows));
   output.Append(",\"timing\":{\"clean_us\":");output.Append(std::to_string(menu_frame->clean_us));
   output.Append(",\"blit_us\":");output.Append(std::to_string(menu_frame->blit_us));
   output.Append(",\"submit_us\":");output.Append(std::to_string(menu_frame->submit_us));
   output.Append(",\"scanout_wait_us\":");output.Append(std::to_string(menu_frame->scanout_wait_us));output.Append("}");
  }
  output.Append("}");
 }
	output.Append(",\"runtime_instance\":");
	if (status.runtime_instance.empty()) output.Append("null");
	else AppendQuoted(&output, status.runtime_instance);
	output.Append(",\"generation\":");
	if (status.generation == 0) output.Append("null");
	else output.Append(std::to_string(status.generation));
	output.Append(",\"inspected_package\":");
	if (inspection == nullptr) {
		output.Append("null");
	} else {
		output.Append("{\"package_id\":");
		AppendQuoted(&output, inspection->package_id);
		output.Append(",\"descriptor\":");
		AppendDescriptor(&output, inspection->descriptor);
		output.Append(",\"persistence_layout\":");
		if (inspection->persistence_layout.id.empty())
			output.Append("null");
		else
			AppendContract(&output, inspection->persistence_layout);
		output.Append(",\"compatible\":");
		output.Append(inspection->compatible ? "true" : "false");
		output.Append(",\"compatibility_error\":");
		AppendError(&output, inspection->compatibility_error);
		output.Append("}");
	}
	if (core_data != nullptr) {
		output.Append(",\"core_data\":{\"package_id\":");
		AppendQuoted(&output, core_data->package_id);
		output.Append(",\"core_id\":");
		AppendQuoted(&output, core_data->core_id);
		output.Append(",\"layout\":");
		if (core_data->layout.id.empty())
			output.Append("null");
		else
			AppendContract(&output, core_data->layout);
		output.Append(",\"mode\":");
		AppendQuoted(&output, core_data->mode);
		output.Append(",\"revision\":");
		AppendQuoted(&output, core_data->revision);
		if (core_data->game_id.empty()) {
			output.Append(",\"paddle_speed\":");
			output.Append(std::to_string(core_data->paddle_speed));
			output.Append(",\"best_rally\":");
			output.Append(std::to_string(core_data->best_rally));
		} else if (core_data->layout.id == native::generated::FesComputerInterfacePcxtMachineID) {
			// A per-game PC/XT record: its game and next-launch settings.
			const PcxtMachineSettings m = native::PcxtSettings(core_data->words);
			output.Append(",\"game_id\":");
			AppendQuoted(&output, core_data->game_id);
			output.Append(",\"pcxt_machine\":{\"video_card\":" + std::to_string(m.video_card) +
				",\"mono_tint\":" + std::to_string(m.mono_tint) + "}");
		} else {
			// A per-game pc386 record: its game and next-launch settings.
			const Pc386MachineSettings m = native::Pc386Settings(core_data->words);
			output.Append(",\"game_id\":");
			AppendQuoted(&output, core_data->game_id);
			output.Append(",\"machine\":{\"preset\":" + std::to_string(m.preset) +
				",\"frequency\":" + std::to_string(m.frequency) +
				",\"code_profile\":" + std::to_string(m.code_profile) +
				",\"turbo\":" + std::to_string(m.turbo) +
				",\"sb_base\":" + std::to_string(m.sb_base) +
				",\"sb_irq\":" + std::to_string(m.sb_irq) +
				",\"sb_dma\":" + std::to_string(m.sb_dma) + "}");
		}
		output.Append("}");
	}
	if (media_data != nullptr) {
		output.Append(",\"media_data\":{\"state\":");
		AppendQuoted(&output, media_data->state);
		output.Append(",\"revision\":");
		AppendQuoted(&output, media_data->revision);
		output.Append(",\"bytes\":" + std::to_string(media_data->bytes));
		output.Append(media_data->changed ? ",\"changed\":true}" : ",\"changed\":false}");
	}
	output.Append("}");
	if (!output.ok()) return false;
	*response = output.Take();
	return true;
}

} // namespace

Error ParseRequest(const std::string& line, Request* request)
{
	if (request == nullptr) return Invalid("missing output request");
	json::Value root;
	std::string message;
	if (!json::Parse(line, &root, &message)) return Invalid(message);
	if (root.type != json::Type::object) return Invalid("request must be an object");

	const json::Value* protocol = Find(root, "protocol");
	if (protocol == nullptr) return Invalid("request requires protocol");
	if (protocol->type != json::Type::integer) return Invalid("protocol must be an integer");
	request->protocol = protocol->integer_value;
	const json::Value* operation = Find(root, "operation");
	if (operation == nullptr || operation->type != json::Type::string)
		return Invalid("request requires operation");

	Request parsed;
	parsed.protocol = protocol->integer_value;
	Error error;
	if (parsed.protocol == 2) {
  if(operation->string_value=="configure_menu") {
   const char* const fields[]={"protocol","operation","package_path","package_id"};
   if(!HasOnly(root,fields,4,&error))return error;
   const std::string *path=nullptr,*id=nullptr;
   if(!StringMember(root,"package_path",&path,&error)||!StringMember(root,"package_id",&id,&error))return error;
   if(!Path(*path)||!PackageID(*id))return Invalid("invalid menu package request");
   parsed.operation=Operation::configure_menu;parsed.package_path=*path;parsed.package_id=*id;
  } else if(operation->string_value=="session_display") {
   const char* const fields[]={"protocol","operation","expected_package_id","expected_generation","visible","focus"};
   if(!HasOnly(root,fields,6,&error))return error;
   const std::string *id=nullptr,*focus=nullptr;const auto* visible=Find(root,"visible");
   if(!StringMember(root,"expected_package_id",&id,&error)||!StringMember(root,"focus",&focus,&error))return error;
   // A closed plane always leaves input with the machine.
   if(!PackageID(*id)||!Generation(Find(root,"expected_generation"),&parsed.expected_generation)||
    !visible||visible->type!=json::Type::boolean||(*focus!="machine"&&*focus!="launcher")||
    (*focus=="launcher"&&!visible->boolean_value))
    return Invalid("invalid session display binding, visibility or focus");
   parsed.operation=Operation::session_display;parsed.expected_package_id=*id;
   parsed.visible=visible->boolean_value;parsed.launcher_focus=*focus=="launcher";
  } else if(operation->string_value=="menu_frame_grant"||operation->string_value=="menu_frame_begin") {
   const bool grant=operation->string_value=="menu_frame_grant";
   const char* const fields[]={"protocol","operation","expected_generation","frame_mapping"};
   if(!HasOnly(root,fields,grant?4:3,&error))return error;
   if(const auto* mapping=Find(root,"frame_mapping")) {
    if(mapping->type!=json::Type::boolean)return Invalid("frame_mapping must be boolean");
    parsed.frame_mapping=mapping->boolean_value;
   }
   if(!Generation(Find(root,"expected_generation"),&parsed.expected_generation))
    return Invalid("menu frame needs a nonzero generation");
   parsed.operation=operation->string_value=="menu_frame_grant"?Operation::menu_frame_grant:Operation::menu_frame_begin;
  } else if(operation->string_value=="menu_frame_commit") {
   const char* const fields[]={"protocol","operation","generation","slot","written","list","uploaded"};
   if(!HasOnly(root,fields,7,&error))return error;
   const auto* slot=Find(root,"slot");
   if(!Generation(Find(root,"generation"),&parsed.expected_generation)||
    !BoundedInteger(slot,0,native::generated::FesApplicationMenuSlotCount-1))
    return Invalid("menu commit needs a nonzero generation and a slot");
   parsed.menu_slot=std::uint8_t(slot->integer_value);
   const auto* written=Find(root,"written");const auto* list=Find(root,"list");const auto* uploaded=Find(root,"uploaded");
   // The blitter draws a list frame's slot, so it has no CPU-written regions.
   if(list&&written)return Invalid("menu commit names written regions or a list, not both");
   if(uploaded&&!list)return Invalid("menu uploads need a list");
   if(written){error=ReadMenuRects(*written,&parsed.menu_draw.written);if(!error.ok())return error;}
   if(list){error=ReadMenuList(*list,&parsed.menu_draw);if(!error.ok())return error;}
   if(uploaded){error=ReadMenuSpans(*uploaded,&parsed.menu_draw.uploaded);if(!error.ok())return error;}
   parsed.operation=Operation::menu_frame_commit;
  } else if (operation->string_value == "status" || operation->string_value == "stop" ||
			operation->string_value == "recover_idle") {
			const char* const fields[] = {"protocol", "operation"};
			if (!HasOnly(root, fields, 2, &error)) return error;
			parsed.operation = Operation::status;
			if (operation->string_value == "stop") parsed.operation = Operation::stop;
			if (operation->string_value == "recover_idle")
				parsed.operation = Operation::recover_idle;
		} else if (operation->string_value == "load_parts_core" ||
			operation->string_value == "load_parts_library_core" ||
			operation->string_value == "inspect_parts_core") {
			const bool library = operation->string_value == "load_parts_library_core";
			const char* const fields[] = {"protocol", "operation", "package_path", "package_id",
				"parts", "payload_path", "composition", "data_root"};
			if (!HasOnly(root, fields, library ? 8 : 7, &error)) return error;
			if (library) {
				const std::string* data_root = nullptr;
				if (!StringMember(root, "data_root", &data_root, &error)) return error;
				if (!Path(*data_root)) return Invalid("invalid library parts core-data root");
				parsed.data_root = *data_root;
			}
			const std::string *path = nullptr, *id = nullptr, *payload = nullptr;
			if (!StringMember(root, "package_path", &path, &error) ||
				!StringMember(root, "package_id", &id, &error) ||
				!StringMember(root, "payload_path", &payload, &error)) return error;
			if (!Path(*path) || !Path(*payload) || !PackageID(*id))
				return Invalid("invalid developer parts paths or package identity");
			error = ReadPartsComposition(root, *id, &parsed.composition_request);
			if (!error.ok()) return error;
			parsed.composition_request.payload_path = *payload;
			parsed.package_path = *path;
			parsed.package_id = *id;
			parsed.operation = library ? Operation::load_parts_library_core :
				operation->string_value == "load_parts_core" ?
				Operation::load_parts_core : Operation::inspect_parts_core;
		} else if (operation->string_value == "load_composed_core" &&
            Find(root,"composition") && Find(*Find(root,"composition"),"base_sha256")) {
            const char* const fields[]={"protocol","operation","package_path","package_id","expansion_path","composition"};
            if (!HasOnly(root,fields,6,&error)) return error;
            const std::string *path=nullptr,*id=nullptr;
            if (!StringMember(root,"package_path",&path,&error) || !StringMember(root,"package_id",&id,&error)) return error;
            if (!Path(*path) || !PackageID(*id)) return Invalid("invalid static composition package");
            error=ReadStaticComposition(root,*id,&parsed.composition_request);
            if (!error.ok()) return error;
            parsed.operation=Operation::load_composed_core;parsed.package_path=*path;parsed.package_id=*id;
		} else if (operation->string_value == "load_composed_core" &&
			Find(root, "expansions") != nullptr) {
			const char* const fields[] = {"protocol", "operation", "package_path", "package_id",
				"expansions", "payload_path", "composition"};
			if (!HasOnly(root, fields, 7, &error)) return error;
			const std::string *path = nullptr, *id = nullptr;
			if (!StringMember(root, "package_path", &path, &error) ||
				!StringMember(root, "package_id", &id, &error)) return error;
			if (!Path(*path) || !PackageID(*id))
				return Invalid("invalid composition paths or package identity");
			error = ReadSlotComposition(root, *id, &parsed.composition_request);
			if (!error.ok()) return error;
			parsed.operation = Operation::load_composed_core;
			parsed.package_path = *path;
			parsed.package_id = *id;
		} else if (operation->string_value == "load_composed_core") {
			const char* const fields[]={"protocol","operation","package_path","package_id","expansion_path","payload_path","composition"};
			if (!HasOnly(root,fields,7,&error)) return error;
			const std::string *path=nullptr,*id=nullptr,*expansion=nullptr,*payload=nullptr;
			if (!StringMember(root,"package_path",&path,&error) || !StringMember(root,"package_id",&id,&error) ||
				!StringMember(root,"expansion_path",&expansion,&error) || !StringMember(root,"payload_path",&payload,&error)) return error;
			if (!Path(*path) || !Path(*expansion) || !Path(*payload) || !PackageID(*id)) return Invalid("invalid composition paths or package identity");
			const auto* tuple=Find(root,"composition");
			if (!tuple || tuple->type!=json::Type::object) return Invalid("composition must be an object");
			const char* const tuple_fields[]={"composition_id","package_id","expansion_id","shell_sha256","payload_sha256","payload_size"};
			if (!HasOnly(*tuple,tuple_fields,6,&error)) return error;
			auto& c=parsed.composition_request.composition;
			std::string* destinations[]={&c.id,&c.package_id,&c.expansion_id,&c.shell_sha256,&c.payload_sha256};
			for (unsigned i=0;i<5;++i) {
				const std::string* value=nullptr;
				if (!StringMember(*tuple,tuple_fields[i],&value,&error)) return error;
				if (!PackageID(*value)) return Invalid("composition identities must be lowercase SHA-256");
				*destinations[i]=*value;
			}
			const auto* size=Find(*tuple,"payload_size");
			if (!size || size->type!=json::Type::integer || size->integer_value<40408 || size->integer_value>32*1024*1024 || c.package_id!=*id)
				return Invalid("invalid composition size or package binding");
			c.payload_size=static_cast<std::uint64_t>(size->integer_value);
			parsed.operation=Operation::load_composed_core;parsed.package_path=*path;parsed.package_id=*id;
			parsed.composition_request.expansion_path=*expansion;parsed.composition_request.payload_path=*payload;
		} else if (operation->string_value == "load_rom_core" ||
			operation->string_value == "load_rom_library_core" ||
			operation->string_value == "load_rom_composed_core") {
			const bool library = operation->string_value == "load_rom_library_core";
			const bool composed = operation->string_value == "load_rom_composed_core";
			const bool two_sources = Find(root, "rom_links") != nullptr;
			const bool slots = Find(root, "expansions") != nullptr;
			const bool parts = Find(root, "parts") != nullptr;
			// A launch-time upload names the ROM source in place of a linked
			// bitstream: one source, no composition.
			const bool upload = Find(root, "firmware_path") != nullptr;
			if (upload && (two_sources || composed))
				return Invalid("firmware_path requires a single-ROM plain or library load");
			const char* const programmed_key = upload ? "firmware_path" : "programmed_path";
			const char* plain[] = {"protocol","operation","package_path","package_id",programmed_key,two_sources ? "rom_links" : "rom_link", "initial_media"};
			const char* with_root[] = {"protocol","operation","package_path","package_id","data_root",programmed_key,two_sources ? "rom_links" : "rom_link", "initial_media", "game_id"};
			const char* with_cart[] = {"protocol","operation","package_path","package_id",parts ? "parts" : slots ? "expansions" : "expansion_path","payload_path","composition","programmed_path",two_sources ? "rom_links" : "rom_link", "initial_media"};
			const char* const* fields = plain;
			unsigned count = 7;
			if (library) { fields = with_root; count = 9; }
			if (composed) { fields = with_cart; count = 10; }
			if (!HasOnly(root, fields, count, &error)) return error;
			if (const auto* initial = Find(root, "initial_media")) {
				if (two_sources || initial->type != json::Type::object)
					return Invalid("initial_media requires a single-ROM load and object");
				const char* keys[] = {"path", "size", "unit", "data_root", "game_id", "base_media_id"};
				if (!HasOnly(*initial, keys, 6, &error)) return error;
				const std::string *path = nullptr, *data_root = nullptr, *game = nullptr, *base = nullptr;
				if (!StringMember(*initial, "path", &path, &error) ||
					!StringMember(*initial, "data_root", &data_root, &error) ||
					!StringMember(*initial, "game_id", &game, &error) ||
					!StringMember(*initial, "base_media_id", &base, &error)) return error;
				const auto* initial_size = Find(*initial, "size");
				const bool pcxt_size = initial_size && initial_size->type == json::Type::integer &&
					initial_size->integer_value == native::generated::FesComputerPcxtFloppyBytes;
				const bool st_size = BoundedInteger(initial_size, native::generated::FesComputerAtariStFloppyGeometryMinBytes,
					native::generated::FesComputerAtariStFloppyGeometryMaxBytes) &&
					native::InferAtariStGeometry(static_cast<std::uint32_t>(initial_size->integer_value));
				if (!Path(*path) || !Path(*data_root) || !PackageID(*base) || game->empty() || game->size() > 256 ||
					!BoundedInteger(Find(*initial, "unit"), 0, 0) ||
					(!pcxt_size && !st_size))
					return Invalid("invalid initial disk paths, identity or geometry");
				bool hyphen = true;
				for (char c : *game) {
					if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-') || (c == '-' && hyphen))
						return Invalid("invalid initial disk game identity");
					hyphen = c == '-';
				}
				if (hyphen) return Invalid("invalid initial disk game identity");
				parsed.has_initial_media = true;
				parsed.initial_media.path = *path;
				parsed.initial_media.data_root = *data_root;
				parsed.initial_media.size = static_cast<std::uint32_t>(initial_size->integer_value);
				parsed.initial_media.binding = {*game, *base, 0};
			}
			const std::string *path=nullptr,*id=nullptr,*programmed=nullptr;
			if (!StringMember(root,"package_path",&path,&error) || !StringMember(root,"package_id",&id,&error) ||
				!StringMember(root,programmed_key,&programmed,&error)) return error;
			if (!Path(*path) || !Path(*programmed) || !PackageID(*id)) return Invalid("invalid ROM load paths or identity");
			parsed.package_path=*path; parsed.package_id=*id;
			(upload ? parsed.firmware_path : parsed.programmed_path)=*programmed;
			const auto* link=Find(root,two_sources ? "rom_links" : "rom_link");
			if (two_sources) {
				error = ReadROMLinks(*link, &parsed.rom_links);
				if (!error.ok()) return error;
			} else {
			if (!link || link->type!=json::Type::object) return Invalid("rom_link must be an object");
			const char* keys[]={"rom_id","map_sha256","source_sha256","programmed_sha256","source_size","programmed_size"};
			if (!HasOnly(*link,keys,6,&error)) return error;
			std::string* destinations[]={&parsed.rom_link.rom_id,&parsed.rom_link.map_sha256,
				&parsed.rom_link.source_sha256,&parsed.rom_link.programmed_sha256};
			for (unsigned i=0;i<4;++i) {
				const std::string* value=nullptr;
				if (!StringMember(*link,keys[i],&value,&error)) return error;
				if (i ? !PackageID(*value) : (value->empty() || value->find('\0')!=std::string::npos))
					return Invalid("invalid ROM link identity");
				*destinations[i]=*value;
			}
			std::uint64_t* sizes[]={&parsed.rom_link.source_size,&parsed.rom_link.programmed_size};
			for (unsigned i=0;i<2;++i) {
				const auto* value=Find(*link,keys[i+4]);
				if (!value || value->type!=json::Type::integer || value->integer_value<=0)
					return Invalid("invalid ROM link size");
				*sizes[i]=static_cast<std::uint64_t>(value->integer_value);
			}
			}
			parsed.operation = Operation::load_rom_core;
			if (library) {
				const std::string* root_path=nullptr;
				if (!StringMember(root,"data_root",&root_path,&error) || !Path(*root_path))
					return Invalid("invalid initialized core data root");
				if (const auto* game = Find(root, "game_id")) {
					if (game->type != json::Type::string || !native::ValidLibraryGameID(game->string_value))
						return Invalid("invalid core-data game identity");
					parsed.game_id = game->string_value;
				}
				if (parsed.has_initial_media && !parsed.game_id.empty() &&
					parsed.initial_media.binding.game_id != parsed.game_id)
					return Invalid("initial_media game_id must match request game_id");
				parsed.data_root=*root_path;
				parsed.operation = Operation::load_rom_library_core;
			}
			if (composed && parts) {
				error = ReadPartsComposition(root, *id, &parsed.composition_request);
				if (!error.ok()) return error;
				parsed.operation = Operation::load_rom_composed_core;
			} else if (composed && slots) {
				error = ReadSlotComposition(root, *id, &parsed.composition_request);
				if (!error.ok()) return error;
				parsed.operation = Operation::load_rom_composed_core;
			} else if (composed) {
				const std::string *expansion=nullptr,*payload=nullptr;
				if (!StringMember(root,"expansion_path",&expansion,&error) || !StringMember(root,"payload_path",&payload,&error) ||
					!Path(*expansion) || !Path(*payload))
					return Invalid("invalid initialized composition paths");
				const auto* tuple=Find(root,"composition");
				if (!tuple || tuple->type!=json::Type::object) return Invalid("composition must be an object");
				const char* const tuple_fields[]={"composition_id","package_id","expansion_id","shell_sha256","payload_sha256","payload_size"};
				if (!HasOnly(*tuple,tuple_fields,6,&error)) return error;
				auto& c=parsed.composition_request.composition;
				std::string* destinations[]={&c.id,&c.package_id,&c.expansion_id,&c.shell_sha256,&c.payload_sha256};
				for (unsigned i=0;i<5;++i) {
					const std::string* value=nullptr;
					if (!StringMember(*tuple,tuple_fields[i],&value,&error)) return error;
					if (!PackageID(*value)) return Invalid("composition identities must be lowercase SHA-256");
					*destinations[i]=*value;
				}
				const auto* size=Find(*tuple,"payload_size");
				if (!size || size->type!=json::Type::integer || size->integer_value<40408 || size->integer_value>32*1024*1024 || c.package_id!=*id)
					return Invalid("invalid composition size or package binding");
				c.payload_size=static_cast<std::uint64_t>(size->integer_value);
				parsed.composition_request.expansion_path=*expansion;
				parsed.composition_request.payload_path=*payload;
				parsed.operation = Operation::load_rom_composed_core;
			}
		} else if (operation->string_value == "load_initialized_core" ||
			operation->string_value == "load_initialized_library_core" ||
			operation->string_value == "load_initialized_composed_core") {
			const bool library = operation->string_value == "load_initialized_library_core";
			const bool composed = operation->string_value == "load_initialized_composed_core";
			const bool slots = Find(root, "expansions") != nullptr;
			const char* plain[] = {"protocol","operation","package_path","package_id","programmed_path","programmed_sha256"};
			const char* with_root[] = {"protocol","operation","package_path","package_id","data_root","programmed_path","programmed_sha256"};
			const char* with_cart[] = {"protocol","operation","package_path","package_id",slots ? "expansions" : "expansion_path","payload_path","composition","programmed_path","programmed_sha256"};
			const char* const* fields = plain;
			unsigned count = 6;
			if (library) { fields = with_root; count = 7; }
			if (composed) { fields = with_cart; count = 9; }
			if (!HasOnly(root, fields, count, &error)) return error;
			const std::string *path=nullptr,*id=nullptr,*programmed=nullptr,*digest=nullptr;
			if (!StringMember(root,"package_path",&path,&error) || !StringMember(root,"package_id",&id,&error) ||
				!StringMember(root,"programmed_path",&programmed,&error) || !StringMember(root,"programmed_sha256",&digest,&error))
				return error;
			if (!Path(*path) || !Path(*programmed) || !PackageID(*id) || !PackageID(*digest))
				return Invalid("invalid initialized core paths or digest");
			parsed.package_path=*path; parsed.package_id=*id;
			parsed.programmed_path=*programmed; parsed.programmed_sha256=*digest;
			parsed.operation = Operation::load_initialized_core;
			if (library) {
				const std::string* root_path=nullptr;
				if (!StringMember(root,"data_root",&root_path,&error) || !Path(*root_path))
					return Invalid("invalid initialized core data root");
				parsed.data_root=*root_path;
				parsed.operation = Operation::load_initialized_library_core;
			}
			if (composed && slots) {
				error = ReadSlotComposition(root, *id, &parsed.composition_request);
				if (!error.ok()) return error;
				parsed.operation = Operation::load_initialized_composed_core;
			} else if (composed) {
				const std::string *expansion=nullptr,*payload=nullptr;
				if (!StringMember(root,"expansion_path",&expansion,&error) || !StringMember(root,"payload_path",&payload,&error) ||
					!Path(*expansion) || !Path(*payload))
					return Invalid("invalid initialized composition paths");
				const auto* tuple=Find(root,"composition");
				if (!tuple || tuple->type!=json::Type::object) return Invalid("composition must be an object");
				const char* const tuple_fields[]={"composition_id","package_id","expansion_id","shell_sha256","payload_sha256","payload_size"};
				if (!HasOnly(*tuple,tuple_fields,6,&error)) return error;
				auto& c=parsed.composition_request.composition;
				std::string* destinations[]={&c.id,&c.package_id,&c.expansion_id,&c.shell_sha256,&c.payload_sha256};
				for (unsigned i=0;i<5;++i) {
					const std::string* value=nullptr;
					if (!StringMember(*tuple,tuple_fields[i],&value,&error)) return error;
					if (!PackageID(*value)) return Invalid("composition identities must be lowercase SHA-256");
					*destinations[i]=*value;
				}
				const auto* size=Find(*tuple,"payload_size");
				if (!size || size->type!=json::Type::integer || size->integer_value<40408 || size->integer_value>32*1024*1024 || c.package_id!=*id)
					return Invalid("invalid composition size or package binding");
				c.payload_size=static_cast<std::uint64_t>(size->integer_value);
				parsed.composition_request.expansion_path=*expansion;
				parsed.composition_request.payload_path=*payload;
				parsed.operation = Operation::load_initialized_composed_core;
			}
		} else if (operation->string_value == "inspect_core" ||
			operation->string_value == "load_core") {
			const char* const fields[] = {
				"protocol", "operation", "package_path", "package_id", "initial_media"};
			if (!HasOnly(root, fields, 5, &error)) return error;
			if (const auto* initial = Find(root, "initial_media")) {
				if (operation->string_value != "load_core" || initial->type != json::Type::object)
					return Invalid("initial_media requires a core load and object");
				const char* keys[] = {"path", "size", "unit", "data_root", "game_id", "base_media_id"};
				if (!HasOnly(*initial, keys, 6, &error)) return error;
				const std::string *path = nullptr, *data_root = nullptr, *game = nullptr, *base = nullptr;
				if (!StringMember(*initial, "path", &path, &error) ||
					!StringMember(*initial, "data_root", &data_root, &error) ||
					!StringMember(*initial, "game_id", &game, &error) ||
					!StringMember(*initial, "base_media_id", &base, &error)) return error;
				if (!Path(*path) || !Path(*data_root) || !PackageID(*base) || game->empty() || game->size() > 256 ||
					!BoundedInteger(Find(*initial, "unit"), 0, 0) ||
					!BoundedInteger(Find(*initial, "size"), native::generated::FesComputerPcxtFloppyBytes,
						native::generated::FesComputerPcxtFloppyBytes)) return Invalid("invalid initial PC/XT disk");
				bool hyphen = true;
				for (char c : *game) {
					if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-') || (c == '-' && hyphen))
						return Invalid("invalid initial disk game identity");
					hyphen = c == '-';
				}
				if (hyphen) return Invalid("invalid initial disk game identity");
				parsed.has_initial_media = true;
				parsed.initial_media.path = *path;
				parsed.initial_media.data_root = *data_root;
				parsed.initial_media.size = native::generated::FesComputerPcxtFloppyBytes;
				parsed.initial_media.binding = {*game, *base, 0};
			}
			const std::string* package_path = nullptr;
			const std::string* package_id = nullptr;
			if (!StringMember(root, "package_path", &package_path, &error) ||
				!StringMember(root, "package_id", &package_id, &error)) return error;
			if (!Path(*package_path))
				return Invalid("package_path must be an absolute path of at most 4095 bytes");
			if (!PackageID(*package_id))
				return Invalid("package_id must be exactly 64 lowercase hexadecimal characters");
			parsed.operation = operation->string_value == "inspect_core" ?
				Operation::inspect_core : Operation::load_core;
			parsed.package_path = *package_path;
			parsed.package_id = *package_id;
		} else if (operation->string_value == "load_library_core" ||
				   operation->string_value == "inspect_core_data" ||
				   operation->string_value == "update_core_settings") {
			const bool update = operation->string_value == "update_core_settings";
			// game_id keys a fes.computer package's per-game record; a pc386 or
			// pcxt update carries machine settings instead of Pong's paddle speed.
			const bool machine = Find(root, "machine") != nullptr;
			const bool pcxt_machine = Find(root, "pcxt_machine") != nullptr;
			if (update && machine && pcxt_machine)
				return Invalid("settings update cannot include both machine and pcxt_machine");
			const bool load = operation->string_value == "load_library_core";
			if (load && Find(root, "initial_media") && (Find(root, "ata_disk") || Find(root, "floppies")))
				return Invalid("library load cannot combine initial_media with ata_disk or floppies");
			const char* const fields[] = {"protocol", "operation", "package_path", "package_id",
				"data_root", "game_id", update ? "expected_revision" : "ata_disk",
				pcxt_machine ? "pcxt_machine" : (machine ? "machine" : "paddle_speed")};
			const char* const load_fields[] = {"protocol", "operation", "package_path", "package_id",
				"data_root", "game_id", "ata_disk", "floppies", "initial_media"};
			if (!(load ? HasOnly(root, load_fields, 9, &error) : HasOnly(root, fields, update ? 8 : 6, &error)))
				return error;
			if (const auto* initial = Find(root, "initial_media")) {
				if (initial->type != json::Type::object)
					return Invalid("initial_media requires a core load and object");
				const char* keys[] = {"path", "size", "unit", "data_root", "game_id", "base_media_id"};
				if (!HasOnly(*initial, keys, 6, &error)) return error;
				const std::string *path = nullptr, *media_root = nullptr, *game = nullptr, *base = nullptr;
				if (!StringMember(*initial, "path", &path, &error) ||
					!StringMember(*initial, "data_root", &media_root, &error) ||
					!StringMember(*initial, "game_id", &game, &error) ||
					!StringMember(*initial, "base_media_id", &base, &error)) return error;
				if (!Path(*path) || !Path(*media_root) || !PackageID(*base) || !native::ValidLibraryGameID(*game) ||
					!BoundedInteger(Find(*initial, "unit"), 0, 0) ||
					!BoundedInteger(Find(*initial, "size"), native::generated::FesComputerPcxtFloppyBytes,
						native::generated::FesComputerPcxtFloppyBytes))
					return Invalid("invalid initial PC/XT disk");
				parsed.has_initial_media = true;
				parsed.initial_media.path = *path;
				parsed.initial_media.data_root = *media_root;
				parsed.initial_media.size = native::generated::FesComputerPcxtFloppyBytes;
				parsed.initial_media.binding = {*game, *base, 0};
			}
			if (const auto* floppies = Find(root, "floppies")) {
				// pc386's launch disks: at most one each for A: (unit 1) and
				// B: (unit 2), each a staged image and media-data root, bound
				// to the request's game as the ATA disk is.
				const auto* launch_game = Find(root, "game_id");
				if (floppies->type != json::Type::array || floppies->array.empty() ||
					floppies->array.size() > 2 || !launch_game || launch_game->type != json::Type::string)
					return Invalid("floppies must list one or two launch disks of the request's game");
				for (const auto& floppy : floppies->array) {
					const char* keys[] = {"unit", "path", "size", "data_root", "base_media_id", "write_protected"};
					if (floppy.type != json::Type::object || !HasOnly(floppy, keys, 6, &error))
						return Invalid("invalid launch floppy");
					const std::string *path = nullptr, *media_root = nullptr, *base = nullptr;
					const std::string* game = &launch_game->string_value;
					if (!StringMember(floppy, "path", &path, &error) ||
						!StringMember(floppy, "data_root", &media_root, &error) ||
						!StringMember(floppy, "base_media_id", &base, &error)) return error;
					const auto* unit = Find(floppy, "unit");
					const auto* size = Find(floppy, "size");
					if (!Path(*path) || !Path(*media_root) || !PackageID(*base) ||
						!native::ValidLibraryGameID(*game) ||
						!BoundedInteger(unit, native::generated::FesComputerPcFloppyUnitA, native::generated::FesComputerPcFloppyUnitB) ||
						!BoundedInteger(size, 0, native::generated::FesComputerMediaMaxBytes) ||
						!native::PcFloppySizeAdmitted(static_cast<std::size_t>(size->integer_value)))
						return Invalid("invalid launch floppy path, identity or size");
					InitialComputerMedia media;
					media.path = *path;
					media.data_root = *media_root;
					media.size = static_cast<std::uint32_t>(size->integer_value);
					media.binding = {*game, *base, static_cast<std::uint8_t>(unit->integer_value)};
					if (const auto* protect = Find(floppy, "write_protected")) {
						if (protect->type != json::Type::boolean) return Invalid("write_protected must be boolean");
						media.binding.write_protected = protect->boolean_value;
					}
					for (const auto& other : parsed.floppies)
						if (other.binding.unit == media.binding.unit) return Invalid("one launch disk per drive");
					parsed.floppies.push_back(std::move(media));
				}
			}
			if (const auto* disk = Find(root, "ata_disk")) {
				// The staged base image of a fes.media.ata-disk package and its
				// game's chunk-delta root; it binds to the request's game_id.
				// DE25 paged ATA packages accept up to 2 GiB and optional BIOS
				// CMOS 39h translation (0=none, 1=lba, 2=large, 3=rechs);
				// PrepareAtaDisk enforces the active package's exact limit.
				const char* keys[] = {"path", "size", "base_media_id", "data_root", "cylinders", "heads",
					"sectors_per_track", "translation"};
				if (disk->type != json::Type::object || !HasOnly(*disk, keys, 8, &error))
					return Invalid("invalid ATA disk");
				const std::string *path = nullptr, *base = nullptr, *media_root = nullptr;
				if (!StringMember(*disk, "path", &path, &error) || !StringMember(*disk, "base_media_id", &base, &error) ||
					!StringMember(*disk, "data_root", &media_root, &error)) return error;
				const auto* size = Find(*disk, "size");
				const auto* cylinders = Find(*disk, "cylinders");
				const auto* heads = Find(*disk, "heads");
				const auto* sectors = Find(*disk, "sectors_per_track");
				std::uint8_t translation = 0;
				if (const auto* trans = Find(*disk, "translation")) {
					if (!BoundedInteger(trans, 0, native::generated::FesDe25AtaPagedTranslationRechs))
						return Invalid("invalid ATA disk paths, identity or geometry");
					translation = static_cast<std::uint8_t>(trans->integer_value);
				}
				if (!Path(*path) || !Path(*media_root) || !PackageID(*base) || !Find(root, "game_id") ||
					!BoundedInteger(size, 0, native::generated::FesDe25AtaPagedMaxBytes) ||
					!BoundedInteger(cylinders, 0, 0xffff) || !BoundedInteger(heads, 0, 0xffff) ||
					!BoundedInteger(sectors, 0, 0xffff) ||
					!native::ValidAtaDiskGeometry(static_cast<std::uint64_t>(size->integer_value),
						static_cast<std::uint32_t>(cylinders->integer_value),
						static_cast<std::uint32_t>(heads->integer_value),
						static_cast<std::uint32_t>(sectors->integer_value),
						native::generated::FesDe25AtaPagedMaxBytes, translation))
					return Invalid("invalid ATA disk paths, identity or geometry");
				parsed.has_ata_disk = true;
				parsed.ata_disk = {*path, static_cast<std::uint32_t>(size->integer_value), *base, *media_root,
					static_cast<std::uint16_t>(cylinders->integer_value),
					static_cast<std::uint16_t>(heads->integer_value),
					static_cast<std::uint16_t>(sectors->integer_value), translation};
			}
			if (const auto* game = Find(root, "game_id")) {
				if (game->type != json::Type::string || !native::ValidLibraryGameID(game->string_value))
					return Invalid("invalid core-data game identity");
				parsed.game_id = game->string_value;
			}
			if (parsed.has_initial_media &&
				(parsed.game_id.empty() || parsed.initial_media.binding.game_id != parsed.game_id))
				return Invalid("initial_media game_id must match request game_id");
			const std::string *path = nullptr, *id = nullptr, *data_root = nullptr;
			if (!StringMember(root, "package_path", &path, &error) ||
				!StringMember(root, "package_id", &id, &error) ||
				!StringMember(root, "data_root", &data_root, &error))
				return error;
			if (!Path(*path) || !Path(*data_root) || !PackageID(*id))
				return Invalid("invalid core-data package or root");
			parsed.package_path = *path;
			parsed.package_id = *id;
			parsed.data_root = *data_root;
			parsed.operation = operation->string_value == "load_library_core"
								   ? Operation::load_library_core
								   : Operation::inspect_core_data;
			if (update) {
				const std::string* revision = nullptr;
				if (!StringMember(root, "expected_revision", &revision, &error))
					return error;
				if (*revision != "absent" && !PackageID(*revision))
					return Invalid("invalid settings revision");
				if (machine) {
					const auto* settings = Find(root, "machine");
					const char* const keys[] = {"preset", "frequency", "code_profile", "turbo",
						"sb_base", "sb_irq", "sb_dma"};
					if (settings->type != json::Type::object || !HasOnly(*settings, keys, 7, &error))
						return Invalid("invalid pc386 machine settings");
					std::uint16_t* destinations[] = {&parsed.settings.machine.preset,
						&parsed.settings.machine.frequency, &parsed.settings.machine.code_profile,
						&parsed.settings.machine.turbo, &parsed.settings.machine.sb_base,
						&parsed.settings.machine.sb_irq, &parsed.settings.machine.sb_dma};
					for (unsigned i = 0; i < 7; ++i) {
						const auto* value = Find(*settings, keys[i]);
						if (!BoundedInteger(value, 0, 0xffff))
							return Invalid("invalid pc386 machine settings");
						*destinations[i] = static_cast<std::uint16_t>(value->integer_value);
					}
					parsed.settings.pc386 = true;
				} else if (pcxt_machine) {
					const auto* settings = Find(root, "pcxt_machine");
					const char* const keys[] = {"video_card", "mono_tint"};
					if (settings->type != json::Type::object || !HasOnly(*settings, keys, 2, &error))
						return Invalid("invalid pcxt machine settings");
					const auto* card = Find(*settings, "video_card");
					const auto* tint = Find(*settings, "mono_tint");
					if (!BoundedInteger(card, 0, native::generated::FesComputerPcxtVideoCardMax) ||
						!BoundedInteger(tint, 0, native::generated::FesComputerPcxtMonoTintMax))
						return Invalid("invalid pcxt machine settings");
					parsed.settings.pcxt_machine.video_card = static_cast<std::uint16_t>(card->integer_value);
					parsed.settings.pcxt_machine.mono_tint = static_cast<std::uint16_t>(tint->integer_value);
					parsed.settings.pcxt = true;
				} else {
					const auto* speed = Find(root, "paddle_speed");
					if (!BoundedInteger(speed, 0, 2))
						return Invalid("invalid settings revision or paddle speed");
					parsed.settings.paddle_speed = static_cast<std::uint16_t>(speed->integer_value);
				}
				parsed.operation = Operation::update_core_settings;
				parsed.expected_revision = *revision;
			}
		} else if (operation->string_value == "set_controller") {
			const char* const fields[] = {"protocol", "operation", "package_id",
				"expected_generation", "port", "buttons", "keypad"};
			if (!HasOnly(root, fields, 7, &error)) return error;
			const std::string* package = nullptr;
			if (!StringMember(root, "package_id", &package, &error)) return error;
			const auto* generation = Find(root, "expected_generation");
			const auto* port = Find(root, "port");
			const auto* buttons = Find(root, "buttons");
			const auto* keypad = Find(root, "keypad");
			using namespace native::generated;
			if (!PackageID(*package) || !generation || generation->type != json::Type::integer ||
				generation->integer_value <= 0 || !port || port->type != json::Type::integer ||
				port->integer_value < 0 || port->integer_value >= FesApplicationControllerPortCount ||
				!buttons || buttons->type != json::Type::integer || buttons->integer_value < 0 ||
				buttons->integer_value > FesApplicationControllerButtonMask ||
				!keypad || keypad->type != json::Type::integer || keypad->integer_value < 0 ||
				keypad->integer_value > FesApplicationControllerKeypadMask)
				return Invalid("invalid controller snapshot");
			parsed.operation = Operation::set_controller;
			parsed.package_id = *package;
			parsed.expected_generation = static_cast<std::uint64_t>(generation->integer_value);
			parsed.controller_port = static_cast<std::uint8_t>(port->integer_value);
			parsed.controller_buttons = static_cast<std::uint16_t>(buttons->integer_value);
			parsed.controller_keypad = static_cast<std::uint16_t>(keypad->integer_value);
		} else if (operation->string_value == "set_keyboard") {
			const char* const fields[] = {"protocol", "operation", "runtime_instance", "package_id", "expected_generation", "matrix"};
			if (!HasOnly(root, fields, 6, &error)) return error;
			const std::string* package = nullptr;
			const std::string* instance = nullptr;
			if (!StringMember(root, "package_id", &package, &error)) return error;
			if (!StringMember(root, "runtime_instance", &instance, &error)) return error;
			const json::Value* matrix = Find(root, "matrix");
			if (instance->size() != 32 || *instance == std::string(32, '0') ||
				!std::all_of(instance->begin(), instance->end(), [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); }) ||
				(!package->empty() && !PackageID(*package)) ||
				!Generation(Find(root, "expected_generation"), &parsed.expected_generation) ||
				matrix == nullptr || matrix->type != json::Type::integer ||
				matrix->integer_value < 0 ||
				static_cast<std::uint64_t>(matrix->integer_value) > 0xffffffffffull)
				return Invalid("keyboard matrix must be a 40-bit integer");
			parsed.operation = Operation::set_keyboard;
			parsed.runtime_instance = *instance;
			parsed.package_id = *package;
			parsed.keyboard_matrix =
				static_cast<std::uint64_t>(matrix->integer_value);
		} else if (operation->string_value == "load_media_stream") {
			const char* const fields[] = {"protocol", "operation", "path",
				"expected_package_id", "expected_generation", "size", "game_id", "base_media_id", "data_root"};
			if (!HasOnly(root, fields, 9, &error)) return error;
			if (Find(root,"game_id") || Find(root,"base_media_id") || Find(root,"data_root")) {
				const std::string *game = nullptr, *base = nullptr, *directory = nullptr;
				if (!StringMember(root,"game_id",&game,&error) || !StringMember(root,"base_media_id",&base,&error) ||
					!StringMember(root,"data_root",&directory,&error)) return error;
				if (!native::ValidLibraryGameID(*game) || !PackageID(*base) || !Path(*directory))
					return Invalid("invalid library cartridge binding");
				parsed.media_query.game_id = *game;
				parsed.media_query.base_media_id = *base;
				parsed.media_query.data_root = *directory;
			}
			const std::string* path = nullptr;
			const std::string* package = nullptr;
			if (!StringMember(root, "path", &path, &error) ||
				!StringMember(root, "expected_package_id", &package, &error)) return error;
			const auto* generation = Find(root, "expected_generation");
			const auto* size = Find(root, "size");
			if (!Path(*path) || !PackageID(*package) || !generation ||
				!((generation->type == json::Type::integer && generation->integer_value > 0) ||
					generation->type == json::Type::unsigned_integer) ||
				!size || size->type != json::Type::integer ||
				size->integer_value < native::generated::FesSimpleComputerMediaStreamMinBytes ||
				size->integer_value > native::generated::FesSimpleComputerMediaStreamMaxBytes)
				return Invalid("invalid media stream path, binding or size");
			parsed.operation = Operation::load_media_stream;
			parsed.media_path = *path;
			parsed.expected_package_id = *package;
			parsed.expected_generation = generation->type == json::Type::unsigned_integer ?
				generation->unsigned_value : static_cast<std::uint64_t>(generation->integer_value);
			parsed.media_size = static_cast<std::uint32_t>(size->integer_value);
		} else if (operation->string_value == "send_mouse_relative") {
            const char* const fields[] = {"protocol","operation","package_id","expected_generation","dx","dy","buttons"};
            if (!HasOnly(root,fields,7,&error)) return error;
            const std::string* package = nullptr;
            if (!StringMember(root,"package_id",&package,&error)) return error;
            const auto* dx=Find(root,"dx"); const auto* dy=Find(root,"dy"); const auto* buttons=Find(root,"buttons");
            if (!PackageID(*package) || !Generation(Find(root,"expected_generation"),&parsed.expected_generation) ||
                !BoundedInteger(dx,-32768,32767) || !BoundedInteger(dy,-32768,32767) || !BoundedInteger(buttons,0,3))
                return Invalid("invalid relative mouse report");
            parsed.operation=Operation::send_mouse_relative;
            parsed.package_id=*package;
            parsed.mouse_dx=static_cast<std::int16_t>(dx->integer_value);
            parsed.mouse_dy=static_cast<std::int16_t>(dy->integer_value);
            parsed.mouse_buttons=static_cast<std::uint8_t>(buttons->integer_value);
		} else if (operation->string_value == "set_keyboard_hid") {
			using namespace native::generated;
			const char* const fields[] = {"protocol", "operation", "runtime_instance", "package_id",
				"expected_generation", "rows"};
			if (!HasOnly(root, fields, 6, &error)) return error;
			const std::string* package = nullptr;
			const std::string* instance = nullptr;
			if (!StringMember(root, "package_id", &package, &error)) return error;
			if (!StringMember(root, "runtime_instance", &instance, &error)) return error;
			const auto* rows = Find(root, "rows");
			if (instance->size() != 32 || *instance == std::string(32, '0') ||
				!std::all_of(instance->begin(), instance->end(), [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); }) ||
				!PackageID(*package) ||
				!Generation(Find(root, "expected_generation"), &parsed.expected_generation) ||
				rows == nullptr || rows->type != json::Type::array ||
				rows->array.size() != FesComputerKeyboardRowCount)
				return Invalid("invalid keyboard HID snapshot");
			for (std::size_t row = 0; row < rows->array.size(); ++row) {
				if (!BoundedInteger(&rows->array[row], 0, FesComputerKeyboardRowMask))
					return Invalid("invalid keyboard HID snapshot");
				parsed.keyboard_rows[row] = static_cast<std::uint16_t>(rows->array[row].integer_value);
			}
			if ((parsed.keyboard_rows[0] & FesComputerKeyboardReservedRow0Mask) != 0 ||
				(parsed.keyboard_rows[FesComputerKeyboardModifierRow] &
					~FesComputerKeyboardModifierMask) != 0)
				return Invalid("invalid keyboard HID snapshot");
			parsed.operation = Operation::set_keyboard_hid;
			parsed.runtime_instance = *instance;
			parsed.package_id = *package;
		} else if (operation->string_value == "acknowledge_zx81_tape") {
			const char* const fields[] = {"protocol", "operation",
				"expected_package_id", "expected_generation"};
			if (!HasOnly(root, fields, 4, &error)) return error;
			const std::string* package = nullptr;
			if (!StringMember(root, "expected_package_id", &package, &error)) return error;
			if (!PackageID(*package) ||
				!Generation(Find(root, "expected_generation"), &parsed.expected_generation))
				return Invalid("invalid ZX81 tape acknowledgement");
			parsed.operation = Operation::acknowledge_zx81_tape;
			parsed.expected_package_id = *package;
		} else if (operation->string_value == "capture_zx81_tape") {
			const char* const fields[] = {"protocol", "operation", "path",
				"expected_package_id", "expected_generation"};
			if (!HasOnly(root, fields, 5, &error)) return error;
			const std::string* path = nullptr;
			const std::string* package = nullptr;
			if (!StringMember(root, "path", &path, &error) ||
				!StringMember(root, "expected_package_id", &package, &error)) return error;
			if (!Path(*path) || !PackageID(*package) ||
				!Generation(Find(root, "expected_generation"), &parsed.expected_generation))
				return Invalid("invalid ZX81 tape capture");
			parsed.operation = Operation::capture_zx81_tape;
			parsed.media_path = *path;
			parsed.expected_package_id = *package;
		} else if (operation->string_value == "insert_media" ||
			operation->string_value == "eject_media" || operation->string_value == "insert_library_media" ||
            operation->string_value == "save_media") {
			using namespace native::generated;
			const bool library=operation->string_value=="insert_library_media";
            const bool save=operation->string_value=="save_media";
            const bool insert = operation->string_value == "insert_media" || library;
			const char* const insert_fields[] = {"protocol", "operation", "path",
				"expected_package_id", "expected_generation", "unit", "size"};
			const char* const eject_fields[] = {"protocol", "operation",
				"expected_package_id", "expected_generation", "unit"};
			const char* const library_fields[]={"protocol","operation","path","expected_package_id",
                "expected_generation","unit","size","data_root","game_id","base_media_id","write_protected"};
            if (!(library ? HasOnly(root,library_fields,11,&error) : insert ? HasOnly(root, insert_fields, 7, &error) :
                HasOnly(root, eject_fields, 5, &error))) return error;
			const std::string* package = nullptr;
			if (!StringMember(root, "expected_package_id", &package, &error)) return error;
			const auto* unit = Find(root, "unit");
			if (!PackageID(*package) ||
				!Generation(Find(root, "expected_generation"), &parsed.expected_generation) ||
				!BoundedInteger(unit, 0, FesComputerMediaUnitCount - 1))
				return Invalid("invalid media unit binding");
			if (insert) {
				const std::string* path = nullptr;
				if (!StringMember(root, "path", &path, &error)) return error;
				const auto* size = Find(root, "size");
				if (!Path(*path) ||
					!BoundedInteger(size, FesComputerMediaMinBytes, FesComputerMediaMaxBytes))
					return Invalid("invalid media unit path or size");
				parsed.media_path = *path;
				parsed.media_size = static_cast<std::uint32_t>(size->integer_value);
			}
			if(library) {
                const std::string *root_path=nullptr,*game=nullptr,*base=nullptr;
                if(!StringMember(root,"data_root",&root_path,&error)||!StringMember(root,"game_id",&game,&error)||
                   !StringMember(root,"base_media_id",&base,&error)) return error;
                if(!Path(*root_path)||!PackageID(*base)||game->empty()||game->size()>256)
                    return Invalid("invalid library media identity");
                bool hyphen=true;
                for(char c:*game) {
                    if(!((c>='a'&&c<='z')||(c>='0'&&c<='9')||c=='-')||(c=='-'&&hyphen))
                        return Invalid("invalid library game identity");
                    hyphen=c=='-';
                }
                // Unit 0 is the PC/XT or Atari ST drive; units 1 and 2 are
                // pc386's A: and B: (fes.media.pc-floppy).
                const bool pc_floppy=unit->integer_value==FesComputerPcFloppyUnitA||unit->integer_value==FesComputerPcFloppyUnitB;
                if(hyphen||(pc_floppy ? !native::PcFloppySizeAdmitted(parsed.media_size) :
                    unit->integer_value!=0||(parsed.media_size != native::generated::FesComputerPcxtFloppyBytes && !native::InferAtariStGeometry(parsed.media_size))))
                    return Invalid("invalid library disk geometry or identity");
                if(const auto* protect=Find(root,"write_protected")) {
                    if(!pc_floppy) return Invalid("write_protected is for pc386 floppy drives");
                    if(protect->type!=json::Type::boolean) return Invalid("write_protected must be boolean");
                    parsed.media_binding.write_protected=protect->boolean_value;
                }
                parsed.data_root=*root_path;parsed.media_binding.game_id=*game;parsed.media_binding.base_media_id=*base;
                parsed.media_binding.unit=static_cast<std::uint8_t>(unit->integer_value);
            }
            parsed.operation = library?Operation::insert_library_media:save?Operation::save_media:insert ? Operation::insert_media : Operation::eject_media;
			parsed.expected_package_id = *package;
			parsed.media_unit = static_cast<std::uint8_t>(unit->integer_value);
		} else if (operation->string_value == "inspect_media_data" ||
				   operation->string_value == "discard_media_data" ||
				   operation->string_value == "export_media_data") {
			// A saved media record named by its identity, with no package:
			// the namespace a library launch of that game and disk binds.
			// export_media_data also names the new file the image is written to.
			const bool exporting = operation->string_value == "export_media_data";
			const bool discard = operation->string_value == "discard_media_data" || exporting;
			const char* const fields[] = {"protocol", "operation", "data_root", "core_id", "game_id",
				"base_media_id", "unit", "expected_revision", "path"};
			if (!HasOnly(root, fields, exporting ? 9 : discard ? 8 : 7, &error)) return error;
			const std::string *root_path = nullptr, *core = nullptr, *game = nullptr, *base = nullptr;
			if (!StringMember(root, "data_root", &root_path, &error) ||
				!StringMember(root, "core_id", &core, &error) ||
				!StringMember(root, "game_id", &game, &error) ||
				!StringMember(root, "base_media_id", &base, &error)) return error;
			// The store's own identity rules, kept here so parsing does not
			// link the store.
			bool core_ok = !core->empty() && core->size() <= 96 && core->front() >= 'a' && core->front() <= 'z';
			for (char c : *core)
				core_ok = core_ok && ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-');
			if (!Path(*root_path) || !BoundedInteger(Find(root, "unit"), 0, 0) || !core_ok ||
				!native::ValidLibraryGameID(*game) || !PackageID(*base))
				return Invalid("invalid media-data identity");
			if (discard) {
				const std::string* revision = nullptr;
				if (!StringMember(root, "expected_revision", &revision, &error)) return error;
				if (!PackageID(*revision))
					return Invalid("expected_revision must be exactly 64 lowercase hexadecimal characters");
				parsed.expected_revision = *revision;
			}
			parsed.media_query.data_root = *root_path;
			parsed.media_query.core_id = *core;
			parsed.media_query.game_id = *game;
			parsed.media_query.base_media_id = *base;
			if (exporting) {
				const std::string* path = nullptr;
				if (!StringMember(root, "path", &path, &error)) return error;
				if (!Path(*path))
					return Invalid("path must be an absolute path of at most 4095 bytes");
				parsed.media_path = *path;
			}
			parsed.operation = exporting ? Operation::export_media_data
				: discard ? Operation::discard_media_data : Operation::inspect_media_data;
		} else if (operation->string_value == "load_media") {
			const char* const fields_path[] = {"protocol", "operation", "path"};
			const char* const fields_bound[] = {"protocol", "operation", "path",
				"expected_package_id", "expected_generation"};
			const bool bound = Find(root, "expected_package_id") != nullptr ||
				Find(root, "expected_generation") != nullptr;
			if (!(bound ? HasOnly(root, fields_bound, 5, &error)
						: HasOnly(root, fields_path, 3, &error)))
				return error;
			const std::string* path = nullptr;
			if (!StringMember(root, "path", &path, &error)) return error;
			if (!Path(*path))
				return Invalid("path must be an absolute path of at most 4095 bytes");
			parsed.operation = Operation::load_media;
			parsed.media_path = *path;
			if (bound) {
				const std::string* package = nullptr;
				if (!StringMember(root, "expected_package_id", &package, &error))
					return error;
				const auto* generation = Find(root, "expected_generation");
				if (!PackageID(*package) || !generation ||
					!((generation->type == json::Type::integer &&
						  generation->integer_value > 0) ||
						generation->type == json::Type::unsigned_integer))
					return Invalid("invalid media package or generation");
				parsed.expected_package_id = *package;
				parsed.expected_generation =
					generation->type == json::Type::unsigned_integer
						? generation->unsigned_value
						: static_cast<std::uint64_t>(generation->integer_value);
			}
		} else if (operation->string_value == "replace_live_media") {
			const char* const fields[] = {"protocol", "operation", "path",
				"expected_package_id", "expected_generation"};
			if (!HasOnly(root, fields, 5, &error)) return error;
			const std::string* path = nullptr;
			const std::string* package = nullptr;
			if (!StringMember(root, "path", &path, &error) ||
				!StringMember(root, "expected_package_id", &package, &error))
				return error;
			const auto* generation = Find(root, "expected_generation");
			if (!Path(*path) || !PackageID(*package) || !generation ||
				!((generation->type == json::Type::integer &&
					  generation->integer_value > 0) ||
					generation->type == json::Type::unsigned_integer))
				return Invalid("invalid live media path, binding or generation");
			parsed.operation = Operation::replace_live_media;
			parsed.media_path = *path;
			parsed.expected_package_id = *package;
			parsed.expected_generation =
				generation->type == json::Type::unsigned_integer
					? generation->unsigned_value
					: static_cast<std::uint64_t>(generation->integer_value);
		} else if (operation->string_value == "clear_media") {
			const char* const fields[] = {
				"protocol", "operation", "expected_package_id", "expected_generation"};
			if (!HasOnly(root, fields, 4, &error)) return error;
			const std::string* package = nullptr;
			if (!StringMember(root, "expected_package_id", &package, &error))
				return error;
			const auto* generation = Find(root, "expected_generation");
			if (!PackageID(*package) || !generation ||
				!((generation->type == json::Type::integer &&
					  generation->integer_value > 0) ||
					generation->type == json::Type::unsigned_integer))
				return Invalid("invalid clear media binding or generation");
			parsed.operation = Operation::clear_media;
			parsed.expected_package_id = *package;
			parsed.expected_generation =
				generation->type == json::Type::unsigned_integer
					? generation->unsigned_value
					: static_cast<std::uint64_t>(generation->integer_value);
		} else if (operation->string_value == "load_development_rbf") {
			const char* const fields[] = {
				"protocol", "operation", "rbf", "programming_profile"};
			if (!HasOnly(root, fields, 4, &error)) return error;
			const std::string* rbf = nullptr;
			const std::string* profile = nullptr;
			if (!StringMember(root, "rbf", &rbf, &error) ||
				!StringMember(root, "programming_profile", &profile, &error)) return error;
			if (!Path(*rbf))
				return Invalid("rbf must be an absolute path of at most 4095 bytes");
			if (*profile != "development-contained-v1")
				return Invalid("diagnostic programming_profile must be development-contained-v1");
			parsed.operation = Operation::load_development_rbf;
			parsed.rbf = *rbf;
			parsed.programming_profile = *profile;
		} else {
			return Invalid("unknown operation");
		}
		*request = parsed;
		return {};
	}
	return {ErrorCode::unsupported_protocol, "only protocol 2 is supported", "request"};
}

std::string EncodeResponse(std::int64_t, bool ok, const Status& status,
	const std::string& version, const CorePackageInspection* inspected_package,
	const CoreData* core_data,const MenuFrameReply* menu_frame, const MediaDataInspection* media_data)
{
	std::string response;
	if (TryEncodeV2Response(ok, status, version, inspected_package, core_data, menu_frame, media_data, &response))
		return response;
	Status fallback = status;
	fallback.system.clear();
	fallback.core.clear();
	fallback.active_package = {};
	fallback.capabilities.active_interfaces.clear();
	fallback.generation = 0;
	fallback.error = {ErrorCode::io_failed,
		"response exceeds 65536 bytes", "lifecycle"};
	if (TryEncodeV2Response(false, fallback, "-", nullptr, nullptr, nullptr, nullptr, &response))
		return response;
	return "{\"protocol\":2,\"ok\":false,\"state\":\"idle\","
		"\"execution\":\"none\",\"system\":null,\"core\":null,"
		"\"error\":{\"code\":\"io_failed\","
		"\"message\":\"response exceeds 65536 bytes\","
		"\"phase\":\"lifecycle\"},\"version\":\"-\","
		"\"capabilities\":{\"programming_profiles\":[],\"abis\":[],"
		"\"active_interfaces\":[]},\"active_package\":null,"
		"\"runtime_instance\":null,\"generation\":null,\"inspected_package\":null}";
}

} // namespace daemon
} // namespace mister
