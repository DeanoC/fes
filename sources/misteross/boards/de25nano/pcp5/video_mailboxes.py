"""Use the DE25 hard RAM for the target100 video-to-machine bundles."""
import re

RTL = "pcp5_status_snapshot.sv", "pcp5_cdc_ram.sv"


def once(source, old, new):
    if source.count(old) != 1:
        raise ValueError("P5 video crossing changed at " + old.splitlines()[0].decode())
    return source.replace(old, new)


def derive(files, rtl):
    files = files.copy()
    files["pc386_system.sv"] = once(
        files["pc386_system.sv"], b"pc386_snapshot #(.W(64)) pixel_counts (",
        b"pcp5_status_snapshot #(.W(64)) pixel_counts (")
    name = "pc386_presenter.sv"
    presenter = files[name]
    # Keep the existing named TimeQuest min/max/net/data/skew endpoints at the
    # receive side of the RAM. Rename the original *pixel* registers so no
    # obsolete pixel-to-machine fabric paths are silently covered by them.
    fields = rb"epoch|shown_buffer|width|height|request_limit"
    start = presenter.index(b"    // ===== System clock")
    pixel, machine = presenter[:start], presenter[start:]
    pixel = re.sub(rb"\b(" + fields + rb"|request_toggle)\b", rb"pixel_\1", pixel)
    if re.search(rb"\b(" + fields + rb"|request_toggle)\b", pixel):
        raise ValueError("original P5 fetch fields remain in the pixel logic")
    mailbox = b"""    // Publish a settled window one pixel edge after setup. Ordinary
    // updates are at least one raster line apart. Keep a reset publication
    // equally coherent if reset lands immediately after a window update:
    // don't recycle a slot until the three-stage receiver has read it.
    reg request_toggle = 0;
    reg [3:0] fetch_publish_gap = 0;
    wire fetch_write_addr = !pixel_reset && pixel_request_toggle;
    wire fetch_write = fetch_publish_gap == 0 && request_toggle != fetch_write_addr;
    wire [33:0] fetch_write_data = pixel_reset ? 34'd0 :
        {pixel_epoch, pixel_shown_buffer, pixel_width, pixel_height, pixel_request_limit};
    always @(posedge pixel_clk) begin
        if (fetch_write) begin
            request_toggle <= fetch_write_addr;
            fetch_publish_gap <= 4'd8;
        end else if (fetch_publish_gap != 0)
            fetch_publish_gap <= fetch_publish_gap - 4'd1;
    end
    wire [33:0] fetch_read_data;
    wire fetch_read = !reset && request_sync[2] != request_sync[1];
    pcp5_cdc_ram #(.W(34)) fetch_payload (
        .wr_clk(pixel_clk), .wr(fetch_write), .wr_addr(fetch_write_addr), .wr_data(fetch_write_data),
        .rd_clk(clk), .rd(fetch_read), .rd_addr(request_sync[1]), .rd_data(fetch_read_data)
    );
    reg [1:0] fetch_inflight;
    reg [1:0] epoch, shown_buffer;
    reg [9:0] width, height, request_limit;
    always @(posedge clk) begin
        if (reset) begin
            fetch_inflight <= 0;
            {epoch, shown_buffer, width, height, request_limit} <= 0;
        end else begin
            fetch_inflight <= {fetch_inflight[0], fetch_read};
            if (fetch_inflight[0])
                {epoch, shown_buffer, width, height, request_limit} <= fetch_read_data;
        end
    end
"""
    marker = b"    (* async_reg = \"true\" *) reg [2:0] request_sync;\n"
    machine = once(machine, marker, marker + mailbox)
    machine = once(machine, b"            if (request_sync[2] != request_sync[1]) begin\n"
                            b"                // Fields are stable: they change a row or more before the toggle.",
                            b"            if (fetch_inflight[1]) begin")
    files[name] = pixel + machine
    control, native = RTL
    module = b"module pcp5_cdc_ram #("
    header, separator, _ = rtl[native].partition(b"\n);")
    if header.count(module) != 1 or not separator:
        raise ValueError("P5 hard RAM declaration changed")
    files[control] = rtl[control]
    files["pcp5_cdc_ram_decl.sv"] = header.replace(module, b"(* blackbox *) " + module) + separator + b"\nendmodule\n"
    return files


def check_netlist(netlist):
    """Prove the flattened board still connects both ports to distinct clocks."""
    for instance, width in ((b"pixel_counts_payload", 64), (b"machine_presenter_fetch_payload", 34)):
        binding = re.findall(rb"pcp5_cdc_ram\s*#\(\s*\.W\(([^)]*)\)\s*\)\s+"
                             + instance + rb"\s*\(([^;]*)\);", netlist)
        if len(binding) != 1:
            raise ValueError("missing hardened P5 mailbox " + instance.decode())
        raw_width, ports = binding[0]
        parsed = re.fullmatch(rb"(?:\d+'s?d)?(\d+)", raw_width.strip())
        if (parsed is None or int(parsed[1]) != width or not re.search(rb"\.wr_clk\(pixel_clk\)", ports)
                or not re.search(rb"\.rd_clk\(clk\)", ports)):
            raise ValueError("P5 mailbox width or clocks changed at " + instance.decode())


def fit_evidence(report):
    """Reject native compilation that didn't place both true dual-clock RAMs."""
    section = report.split("; Fitter RAM Summary ", 1)
    if len(section) != 2:
        raise ValueError("Quartus did not report fitted RAMs")
    rows = [[cell.strip() for cell in line.split(";")[1:-1]]
            for line in section[1].splitlines()[1:] if line.startswith(";")]
    required = ("Name", "Type", "Mode", "Clock Mode", "Port A Depth", "Port A Width",
                "Port B Depth", "Port B Width", "M20K blocks")
    if not rows or not set(required) <= set(rows[0]):
        raise ValueError("Quartus fitted RAM report changed")
    header = rows[0]
    evidence = {}
    for instance, width in (("pixel_counts_payload", 64), ("machine_presenter_fetch_payload", 34)):
        bank = [dict(zip(header, row)) for row in rows
                if row and "|system|" + instance + "|" in row[0]]
        if (len(bank) != 1 or any(bank[0][field] != expected for field, expected in
                (("Type", "M20K"), ("Mode", "Simple Dual Port"), ("Clock Mode", "Dual Clocks"),
                 ("Port A Depth", "2"), ("Port B Depth", "2"),
                 ("Port A Width", str(width)), ("Port B Width", str(width))))
                or float(bank[0]["M20K blocks"]) < 1):
            raise ValueError("Quartus did not place the intended dual-clock M20K: " + instance)
        evidence[instance] = {field: bank[0][field] for field in required}
    return evidence
