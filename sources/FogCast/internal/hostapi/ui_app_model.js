'use strict';

(function installFogCastAppModel(root) {
  const PALETTE_ALLOWLIST = Object.freeze(['ember', 'lagoon', 'violet', 'sunset', 'forest']);
  const TREATMENT_ALLOWLIST = Object.freeze(['grid', 'rings', 'stripes', 'starlight', 'waves']);
  const PRESENTATION_TEXT_LIMITS = Object.freeze({
    summary: 240,
    year: 20,
    genre: 40,
    studio: 60,
    players: 40,
  });
  const PRESENTATION_FALLBACK = Object.freeze({
    summary: '',
    year: '—',
    genre: '',
    studio: '',
    players: '',
    isFallback: true,
    metadataState: 'fallback_offline',
  });
  const PRESENTATION_STATE_ALLOWLIST = Object.freeze([
    'ready', 'fallback_disabled', 'fallback_unconfigured', 'fallback_no_match',
    'fallback_ambiguous', 'fallback_offline', 'fallback_malformed', 'ready_artwork_error',
  ]);

  function gamesPath(query, extras) {
    const value = String(query || '').trim();
    const extra = extras && typeof extras === 'object' ? extras : {};
    const params = [];
    const push = (key, raw) => {
      if (raw === undefined || raw === null || raw === '' || raw === false) return;
      params.push(`${key}=${encodeURIComponent(String(raw))}`);
    };
    push('q', value);
    push('platform', extra.platform);
    push('collection', extra.collection);
    push('region', extra.region);
    push('genre', extra.genre);
    push('year', extra.year);
    if (extra.sort && extra.sort !== 'title' && extra.sort !== 'recents') {
      push('sort', extra.sort === 'system' ? 'platform' : extra.sort);
    }
    if (extra.hide_prerelease) params.push('hide_prerelease=1');
    if (extra.hide_hacks) params.push('hide_hacks=1');
    push('availability', extra.availability && extra.availability !== 'all' ? extra.availability : '');
    params.push(extra.grouped === 0 || extra.grouped === '0' || extra.grouped === false ? 'grouped=0' : 'grouped=1');
    push('cursor', extra.cursor);
    if (Number(extra.limit) > 0) push('limit', extra.limit);
    return `/api/v1/games?${params.join('&')}`;
  }

  function gameDetailPath(id) {
    return `/api/v1/games/${encodeURIComponent(String(id))}`;
  }

  const GAME_ID_PATTERN = /^[a-z0-9]+(?:-[a-z0-9]+)*$/;
  const ARTWORK_HANDLE_PATTERN = /^[a-f0-9]{64}$/;
  const WALL_WINDOW = 80;
  const HOME_RAIL_LIMIT = 12;
  const HOME_CUSTOM_RAIL_CAP = 6;
  const HOME_SMART_RAILS = Object.freeze([
    Object.freeze({ id: 'continue', name: 'Continue', sort: 'title' }),
    Object.freeze({ id: 'favorites', name: 'Favorites', sort: 'title' }),
    Object.freeze({ id: 'recents', name: 'Recent', sort: 'recents' }),
    Object.freeze({ id: 'unplayed', name: 'Unplayed', sort: 'title' }),
    Object.freeze({ id: 'recently_added', name: 'Recently added', sort: 'recently_added' }),
  ]);

  function collectionFetchSort(collection) {
    const smart = HOME_SMART_RAILS.find(rail => rail && rail.id === collection);
    if (smart && smart.sort) return smart.sort;
    return 'title';
  }

  function catalogSortOverridden(state) {
    return Boolean(state) && (state.libraryView === 'home' || Boolean(state.collection));
  }

  function catalogEffectiveSort(state) {
    if (catalogSortOverridden(state)) return collectionFetchSort(state && state.collection);
    return (state && state.sort) || 'title';
  }

  function catalogSortOverrideLabel(sort) {
    if (sort === 'recently_added') return 'Sort (Recently added)';
    if (sort === 'recents') return 'Sort (Recent)';
    return 'Sort (Title)';
  }

  function catalogSortControlHidden(state) {
    return Boolean(state) && state.libraryView === 'home';
  }

  const HOME_LAUNCH_RECONCILE_RAILS = Object.freeze(['unplayed', 'continue', 'recents']);
  const MAX_ATTRACT_IDLE_SECONDS = 2147483;
  const MAX_ATTRACT_IDLE_MS = 2147483647;
  const RESERVED_COLLECTION_IDS = Object.freeze({
    all: true,
    home: true,
    favorites: true,
    recents: true,
    continue: true,
    unplayed: true,
    recently_added: true,
    'recently-added': true,
  });

  function collectionIDFromName(name) {
    let id = String(name || '').trim().toLowerCase().replace(/[^a-z0-9]+/g, '-').replace(/^-+|-+$/g, '').slice(0, 64);
    if (!id) id = 'collection';
    if (RESERVED_COLLECTION_IDS[id]) id = `${id}-list`.slice(0, 64);
    return id;
  }

  function uniqueCollectionID(name, existing) {
    const used = new Set((Array.isArray(existing) ? existing : []).filter(id => typeof id === 'string' && id));
    const base = collectionIDFromName(name);
    if (!used.has(base)) return base;
    for (let n = 2; n < 1000; n += 1) {
      const suffix = `-${n}`;
      const id = `${base.slice(0, Math.max(1, 64 - suffix.length))}${suffix}`;
      if (!used.has(id) && !RESERVED_COLLECTION_IDS[id]) return id;
    }
    return `${base.slice(0, 55)}-${Date.now().toString(36)}`.slice(0, 64);
  }

  function parseCollection(item) {
    if (!item || typeof item.id !== 'string' || !item.id.trim()) return null;
    const id = item.id.trim();
    return Object.freeze({
      id,
      name: typeof item.name === 'string' && item.name.trim() ? item.name.trim() : id,
      created_at: Number.isFinite(item.created_at) ? item.created_at : 0,
    });
  }

  function parseCollectionList(payload) {
    const list = payload && Array.isArray(payload.collections) ? payload.collections : [];
    return Object.freeze(list.map(parseCollection).filter(Boolean));
  }

  function presentationPath(id) {
    const value = String(id || '').trim();
    if (!GAME_ID_PATTERN.test(value)) throw createError('BAD_REQUEST', 'The live game ID is invalid.');
    return `/api/v1/presentation/games/${encodeURIComponent(value)}`;
  }

  function artworkPath(handle) {
    const value = String(handle || '').trim();
    if (!ARTWORK_HANDLE_PATTERN.test(value)) throw createError('BAD_REQUEST', 'The artwork handle is invalid.');
    return `/api/v1/presentation/artwork/${value}`;
  }

  function mediaPath(handle) {
    const value = String(handle || '').trim();
    if (!ARTWORK_HANDLE_PATTERN.test(value)) throw createError('BAD_REQUEST', 'The artwork handle is invalid.');
    return `/api/v1/presentation/media/${value}`;
  }

  function clientStamp(flightId) {
    const mono = (typeof performance !== 'undefined' && typeof performance.now === 'function')
      ? Math.round(performance.now())
      : 0;
    const stamp = {
      ts_utc: new Date().toISOString(),
      mono_ms: Number.isFinite(mono) && mono >= 0 ? mono : 0,
    };
    const flight = typeof flightId === 'string' ? flightId.trim() : '';
    if (/^[0-9a-f]{8}-[0-9a-f]{4}-4[0-9a-f]{3}-[89ab][0-9a-f]{3}-[0-9a-f]{12}$/i.test(flight)) {
      stamp.flight_id = flight.toLowerCase();
    }
    return Object.freeze(stamp);
  }

  function stampHeaders(stamp) {
    const headers = {};
    if (!stamp || typeof stamp !== 'object') return headers;
    if (stamp.ts_utc) headers['X-FogCast-Client-Ts-Utc'] = String(stamp.ts_utc);
    if (Number.isFinite(stamp.mono_ms) && stamp.mono_ms >= 0) {
      headers['X-FogCast-Client-Mono-Ms'] = String(Math.round(stamp.mono_ms));
    }
    if (stamp.flight_id) headers['X-FogCast-Flight-Id'] = String(stamp.flight_id);
    return headers;
  }

  function launchRequest(game, stamp) {
    const headers = Object.assign({ 'Content-Type': 'application/json' }, stampHeaders(stamp));
    return {
      path: '/api/v1/session/launch',
      options: {
        method: 'POST',
        headers,
        body: JSON.stringify({ game_id: game.id }),
      },
    };
  }

  function launchStatus(launchState, launchMessage) {
    const messages = {
      idle: '',
      launching: 'launching: preparing the selected live game…',
      launch_success: 'launch_success: session accepted by the local host.',
      launch_error: launchMessage || 'launch_error: the launch could not be completed.',
    };
    return {
      text: messages[launchState] || '',
      role: launchState === 'launch_error' ? 'alert' : 'status',
    };
  }

  function isSelectedGame(selectedLiveGame, game) {
    if (!selectedLiveGame || !game) return false;
    if (selectedLiveGame.id === game.id) return true;
    return Boolean(selectedLiveGame.group_key && game.group_key && selectedLiveGame.group_key === game.group_key);
  }

  function presentationIdentity(game) {
    if (!game || typeof game !== 'object') return null;
    return Object.freeze({
      id: game.id,
      title: game.title,
      system: game.system,
    });
  }

  function samePresentationIdentity(left, right) {
    return Boolean(left && right)
      && left.id === right.id
      && left.title === right.title
      && left.system === right.system;
  }

  function detailHeading(game) {
    return game ? cardTitle(game) : 'Select a game';
  }

  function boundedMessage(value, fallback, limit) {
    if (typeof value !== 'string' && typeof value !== 'number') return fallback;
    const text = String(value).trim();
    return text ? text.slice(0, limit) : fallback;
  }

  function createError(code, message, status) {
    const error = new Error(boundedMessage(message, 'The local request could not be completed.', 240));
    error.code = boundedMessage(code, 'REQUEST_FAILED', 48);
    error.status = status;
    return error;
  }

  function safeError(response, payload) {
    const source = payload && payload.error;
    return createError(
      source && source.code,
      source && source.message,
      response && response.status,
    );
  }

  function errorSnapshot(error, fallback) {
    return {
      code: boundedMessage(error && error.code, 'REQUEST_FAILED', 48),
      message: boundedMessage(error && error.message, fallback, 240),
      status: error && Number.isFinite(error.status) ? error.status : 0,
    };
  }

  const CONNECTION_STATES = new Set(['disconnected', 'connecting', 'ready', 'active', 'busy', 'recovery-required']);

  function parseConnection(value) {
    if (!value || typeof value !== 'object' || !CONNECTION_STATES.has(value.state)) {
      throw createError('MALFORMED_RESPONSE', 'The local host returned an invalid target connection.');
    }
    const result = { state: value.state };
    for (const key of ['message', 'address', 'target_id', 'boot_id', 'owner']) {
      if (typeof value[key] === 'string' && value[key].trim()) result[key] = value[key].trim();
    }
    return Object.freeze(result);
  }

  function connectionPresentation(connection) {
    if (!connection) return { state: 'connecting', text: 'Checking target connection…' };
    const labels = {
      disconnected: 'Target disconnected', connecting: 'Target connecting', ready: 'Target ready',
      active: 'Target active', busy: 'Target busy', 'recovery-required': 'Target recovery required',
    };
    const parts = [labels[connection.state]];
    if (connection.state === 'busy' && connection.owner) parts.push(`owned by ${connection.owner}`);
    else if (connection.message) parts.push(connection.message);
    if ((connection.state === 'ready' || connection.state === 'active' || connection.state === 'busy') && connection.address) parts.push(connection.address);
    return { state: connection.state, text: parts.join(' · ') };
  }

  function primitiveSnapshotValue(value) {
    return value === null || (typeof value !== 'object' && typeof value !== 'function')
      ? value
      : undefined;
  }

  function snapshotLiveGame(game, includeVariants) {
    const source = game && typeof game === 'object' ? game : {};
    const id = primitiveSnapshotValue(source.id);
    const title = primitiveSnapshotValue(source.title);
    const system = primitiveSnapshotValue(source.system);
    const kind = primitiveSnapshotValue(source.kind);
    const state = primitiveSnapshotValue(source.state);
    const rootOnline = primitiveSnapshotValue(source.root_online);
    const contentPrepared = primitiveSnapshotValue(source.content_prepared);
    const execution = primitiveSnapshotValue(source.execution);
    if (
      typeof id !== 'string'
      || typeof title !== 'string'
      || typeof system !== 'string'
      || typeof kind !== 'string'
      || typeof state !== 'string'
      || typeof rootOnline !== 'boolean'
      || typeof contentPrepared !== 'boolean'
      || typeof execution !== 'string'
      || !id.trim()
      || !title.trim()
    ) throw createError('MALFORMED_RESPONSE', 'The local host returned an invalid game record.');
    const record = {
      id,
      title,
      system,
      kind,
      state,
      root_online: rootOnline,
      content_prepared: contentPrepared,
      execution,
    };
    const genre = optionalCatalogText(source.genre);
    if (genre) record.genre = genre;
    const year = optionalCatalogText(source.year);
    if (year) record.year = year;
    if (source.favorite === true || source.favorite === false) record.favorite = source.favorite;
    if (Array.isArray(source.collections)) {
      const collections = source.collections
        .filter(item => typeof item === 'string' && /^[a-z0-9]+(?:-[a-z0-9]+)*$/.test(item.trim()))
        .map(item => item.trim());
      if (collections.length) record.collections = Object.freeze(collections);
    }
    if (source.launchable === true || source.launchable === false) record.launchable = source.launchable;
    if (source.firmware_required === true || source.firmware_required === false) record.firmware_required = source.firmware_required;
    if (source.firmware_ready === true || source.firmware_ready === false) record.firmware_ready = source.firmware_ready;
    if (source.package_unavailable === true || source.package_unavailable === false) record.package_unavailable = source.package_unavailable;
    if (source.rom_required === true || source.rom_required === false) record.rom_required = source.rom_required;
    if (source.rom_ready === true || source.rom_ready === false) record.rom_ready = source.rom_ready;
    if (source.video_required === true || source.video_required === false) record.video_required = source.video_required;
    if (source.video_ready === true || source.video_ready === false) record.video_ready = source.video_ready;
    const expansionID = optionalCatalogText(source.expansion_id);
    if (expansionID) record.expansion_id = expansionID;
    if (source.expansion_ready === true || source.expansion_ready === false) record.expansion_ready = source.expansion_ready;
    if (Array.isArray(source.slot_expansions)) {
      // Keep every card, even a malformed one, so an unreadable card still
      // blocks Play the way Go Game.LaunchBlock does.
      record.slot_expansions = Object.freeze(source.slot_expansions.map(card => Object.freeze({
        slot: card && Number.isSafeInteger(card.slot) ? card.slot : 0,
        expansion_id: card && typeof card.expansion_id === 'string' ? card.expansion_id.trim() : '',
        ready: Boolean(card) && card.ready === true,
      })));
    }
    if (typeof source.rom_id === 'string' && source.rom_id.trim()) record.rom_id = source.rom_id.trim();
    if (typeof source.rom_media_id === 'string' && source.rom_media_id.trim()) record.rom_media_id = source.rom_media_id.trim();
    if (typeof source.rom_role === 'string' && source.rom_role.trim()) record.rom_role = source.rom_role.trim();
    if (Number.isSafeInteger(source.rom_source_size) && source.rom_source_size > 0) record.rom_source_size = source.rom_source_size;
    if (source.ready_here === true || source.ready_here === false) record.ready_here = source.ready_here;
    const readyBlock = optionalCatalogText(source.ready_block);
    if (readyBlock) record.ready_block = readyBlock;
    const nextAction = optionalCatalogText(source.next_action);
    if (nextAction) record.next_action = nextAction;
    const placement = optionalCatalogText(source.placement);
    if (placement) record.placement = placement;
    const cover = primitiveSnapshotValue(source.cover);
    if (typeof cover === 'string' && ARTWORK_HANDLE_PATTERN.test(cover)) record.cover = cover;
    const platform = optionalCatalogText(source.platform);
    if (platform) record.platform = platform;
    const canonicalTitle = optionalCatalogText(source.canonical_title);
    if (canonicalTitle) record.canonical_title = canonicalTitle;
    const region = optionalCatalogText(source.region);
    if (region) record.region = region;
    const revision = optionalCatalogText(source.revision);
    if (revision) record.revision = revision;
    const dumpFlags = optionalCatalogText(source.dump_flags);
    if (dumpFlags) record.dump_flags = dumpFlags;
    const groupKey = optionalCatalogText(source.group_key);
    if (groupKey) record.group_key = groupKey;
    const variantCount = primitiveSnapshotValue(source.variant_count);
    if (typeof variantCount === 'number' && Number.isFinite(variantCount) && variantCount > 0) {
      record.variant_count = variantCount;
    }
    if (Array.isArray(source.variants) && includeVariants !== false) {
      record.variants = Object.freeze(source.variants.slice(0, 50).map(item => snapshotLiveGame(item, false)));
    }
    return Object.freeze(record);
  }

  function optionalCatalogText(value) {
    if (value === undefined || value === null || value === '') return undefined;
    return typeof value === 'string' ? value.trim() || undefined : undefined;
  }

  const CATALOG_REGIONS = Object.freeze({
    usa: 'usa', us: 'usa', europe: 'europe', japan: 'japan', world: 'world',
    brazil: 'brazil', korea: 'korea', asia: 'asia', australia: 'australia',
    france: 'france', germany: 'germany', spain: 'spain', italy: 'italy', canada: 'canada',
  });

  // Canonical dump-region tokens from catalog.mapDumpRegion. `other` is the
  // empty/other token, not a catch-all for unlisted regions.
  const DUMP_REGION_TOKENS = Object.freeze([
    'usa', 'japan', 'europe', 'world', 'brazil',
    'korea', 'asia', 'australia',
    'france', 'germany', 'spain', 'italy', 'canada',
    'other',
  ]);

  const DUMP_REGION_LABELS = Object.freeze({
    usa: 'USA',
    japan: 'Japan',
    europe: 'Europe',
    world: 'World',
    brazil: 'Brazil',
    korea: 'Korea',
    asia: 'Asia',
    australia: 'Australia',
    france: 'France',
    germany: 'Germany',
    spain: 'Spain',
    italy: 'Italy',
    canada: 'Canada',
    other: 'Other',
  });

  function catalogDumpRegions() {
    return DUMP_REGION_TOKENS.slice();
  }

  function regionLabel(region) {
    const normalizedRegion = String(region || '').trim();
    return DUMP_REGION_LABELS[normalizedRegion] || normalizedRegion;
  }

  function catalogRegion(title) {
    const tags = [];
    let current = String(title || '').trim();
    while (current) {
      const close = current[current.length - 1];
      const open = close === ')' ? '(' : close === ']' ? '[' : '';
      if (!open) break;
      const index = current.lastIndexOf(open);
      if (index <= 0) break;
      tags.push(current.slice(index + 1, -1).trim().toLowerCase());
      current = current.slice(0, index).trim();
    }
    for (const tag of tags) {
      const first = tag.split(',')[0].trim();
      if (CATALOG_REGIONS[first]) return CATALOG_REGIONS[first];
    }
    return 'other';
  }

  function dumpSuffix(value) {
    const first = String(value || '').split(',')[0].trim();
    if (CATALOG_REGIONS[first]) return true;
    if (/^rev(\s+\S+)?$/.test(first)) return true;
    return first === 'beta' || first === 'proto' || first === 'sample' || first === 'demo' || first === 'unl';
  }

  function displayTitle(title) {
    let current = String(title || '').trim();
    while (current) {
      const close = current[current.length - 1];
      const open = close === ')' ? '(' : close === ']' ? '[' : '';
      if (!open) break;
      const index = current.lastIndexOf(open);
      if (index <= 0) break;
      const inside = current.slice(index + 1, -1).trim().toLowerCase();
      if (!dumpSuffix(inside)) break;
      current = current.slice(0, index).trim();
    }
    return current || String(title || '').trim();
  }

  const CATALOG_PLATFORM_LABELS = Object.freeze({
    megadrive: 'Mega Drive',
    snes: 'SNES',
    nes: 'NES',
    gb: 'Game Boy',
    gbc: 'Game Boy Color',
    gba: 'Game Boy Advance',
    n64: 'Nintendo 64',
    psx: 'PlayStation',
    sms: 'Sega Master System',
    gg: 'Game Gear',
    pce: 'PC Engine',
    '32x': '32X',
    saturn: 'Saturn',
    dc: 'Dreamcast',
    psp: 'PSP',
    nds: 'Nintendo DS',
    arcade: 'Arcade',
    a2600: 'Atari 2600',
    coleco: 'ColecoVision',
    lynx: 'Atari Lynx',
    ngp: 'Neo Geo Pocket',
    ws: 'WonderSwan',
    wsc: 'WonderSwan Color',
    a7800: 'Atari 7800',
    intv: 'Intellivision',
  });

  function systemLabel(system) {
    return CATALOG_PLATFORM_LABELS[system] || String(system || '');
  }

  function sourceLabel(state) {
    if (state === 'available') return 'Ready';
    if (state === 'missing') return 'Offline';
    if (state === 'invalid') return 'Unreadable';
    return String(state || '');
  }

  function meshUnavailableReason(game) {
    switch (game && game.ready_block) {
      case 'distant': return 'This title is not on this machine.';
      case 'lease_held': return 'In use. Someone else is playing on this machine. You can play when they’re done.';
      case 'version_skew': return 'Can’t play here yet.';
      case 'content_missing': return 'A required part of this title is missing.';
      case 'no_capable_executor':
      case 'invalid':
      case 'placement_unresolved':
      case 'placement_fail_closed': return 'This title cannot play on the current setup.';
      case 'ensure_in_progress': return 'Still resolving whether this title can play here.';
      default: return '';
    }
  }

  function readyBlockCode(game) {
    return game && typeof game.ready_block === 'string' ? game.ready_block.trim() : '';
  }

  function playAvailability(game, extra) {
    extra = extra && typeof extra === 'object' ? extra : {};
    if (extra.resolutionState === 'loading') {
      return { state: 'checking', label: 'Checking', reason: 'Checking every way to play this title.' };
    }
    if (extra.resolutionState === 'error') {
      return { state: 'unavailable', label: 'Unavailable', reason: extra.resolutionError || 'Could not check every way to play this title. Retry detail.' };
    }
    if (extra.catalogLoading && !game) {
      return { state: 'checking', label: 'Checking', reason: 'Still resolving whether this title can play here.' };
    }
    if (extra.needsChoice) {
      return {
        state: 'needs_choice',
        label: 'Needs a choice',
        reason: extra.choiceReason || 'This title can play in more than one way. Choose one.',
      };
    }
    if (!game) {
      return { state: 'unavailable', label: 'Unavailable', reason: 'Select a game first.' };
    }
    // Only an in-progress ensure is Checking. Every other false ready_here,
    // including an empty or unknown block, is Unavailable.
    if (game.ready_here === false && readyBlockCode(game) === 'ensure_in_progress') {
      return { state: 'checking', label: 'Checking', reason: 'Still resolving whether this title can play here.' };
    }
    const blocked = launchBlockReason(game);
    if (blocked) {
      return { state: 'unavailable', label: 'Unavailable', reason: blocked };
    }
    return { state: 'ready', label: 'Ready', reason: '' };
  }

  function titlesPath() {
    return '/api/v1/library/titles';
  }

  function editionPreferencesPath() {
    return '/api/v1/library/edition-preferences';
  }

  function parseLibraryTitles(payload) {
    if (!payload || !Array.isArray(payload.titles)) return [];
    return payload.titles.filter(title => title && typeof title.title_id === 'string' && title.title_id.trim());
  }

  function titleOptionList(title) {
    if (!title || !Array.isArray(title.options)) return [];
    return title.options.filter(option => option && typeof option.source_game_id === 'string' && option.source_game_id.trim());
  }

  // choiceGameRows is the catalog plus the open game, including edition variants.
  // A later row for the same id wins so a detail refresh beats a stale card.
  function choiceGameRows(game, games) {
    const rows = [];
    const push = item => {
      if (!item || typeof item !== 'object') return;
      rows.push(item);
      if (Array.isArray(item.variants)) {
        item.variants.forEach(variant => {
          if (variant && typeof variant === 'object') rows.push(variant);
        });
      }
    };
    if (Array.isArray(games)) games.forEach(push);
    push(game);
    return rows;
  }

  function findGameRow(rows, id) {
    if (!id || !Array.isArray(rows)) return null;
    let found = null;
    for (const game of rows) {
      if (game && game.id === id) found = game;
    }
    return found;
  }

  // viableTitleOptions keeps a backend only when its resolved game row is
  // launch-eligible. Inventory `available` is not session Ready: ready_here
  // false (lease, skew, empty block) and every other launch block drop the
  // option. The caller must resolve missing rows before counting choices.
  function viableTitleOptions(title, games) {
    const rows = choiceGameRows(null, games);
    return titleOptionList(title).filter(option => {
      const row = findGameRow(rows, option.source_game_id);
      return Boolean(row) && launchBlockReason(row) === '';
    });
  }

  function titleForPreference(titles, gameID) {
    if (!gameID || !Array.isArray(titles)) return null;
    for (const title of titles) {
      if (!title) continue;
      if (title.title_id === gameID) return title;
      const options = Array.isArray(title.options) ? title.options : [];
      if (options.some(option => option && option.source_game_id === gameID)) return title;
    }
    return null;
  }

  function titleForGame(titles, game) {
    if (!game || !Array.isArray(titles)) return null;
    for (const title of titles) {
      if (title.title_id === game.id) return title;
      const options = Array.isArray(title.options) ? title.options : [];
      if (options.some(option => option && option.source_game_id === game.id)) return title;
    }
    return null;
  }

  function backendOptionLabel(option) {
    if (!option) return 'Play';
    if (option.execution === 'fpga_native' || option.execution === 'fpga_development') return 'FPGA';
    return option.execution || option.source_game_id;
  }

  function canonicalEditionQuery(value) {
    const text = String(value || '').trim().toLowerCase();
    let out = '';
    let spaced = false;
    for (const ch of text) {
      if ((ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9')) {
        out += ch;
        spaced = false;
      } else if ((ch === ' ' || ch === '\t') && out && !spaced) {
        out += ' ';
        spaced = true;
      }
    }
    return out.trim();
  }

  function savedSourceGameID(title, game, picks, options) {
    if (!title || !picks || !Array.isArray(options)) return '';
    const known = id => typeof id === 'string' && options.some(option => option.source_game_id === id);
    // Household pick against the canonical title first, then the title query.
    // A catalog id that happens to equal a source id is not a choice.
    if (known(picks[title.title_id])) return picks[title.title_id];
    const query = canonicalEditionQuery(game && game.title);
    if (query && known(picks[query])) return picks[query];
    return '';
  }

  // playLookup indexes titles and game rows once, for callers that resolve
  // many games against the same catalog (every card in a render). It answers
  // as titleForGame and findGameRow(choiceGameRows(game, games), id) do: the
  // first title that names the game, and the last row for an id, with the
  // open game and its variants last.
  function playLookup(titles, games) {
    const byGame = new Map();
    (Array.isArray(titles) ? titles : []).forEach(title => {
      if (!title) return;
      const ids = [title.title_id];
      (Array.isArray(title.options) ? title.options : []).forEach(option => {
        if (option) ids.push(option.source_game_id);
      });
      ids.forEach(id => {
        if (typeof id === 'string' && !byGame.has(id)) byGame.set(id, title);
      });
    });
    const rows = new Map();
    choiceGameRows(null, games).forEach(row => rows.set(row.id, row));
    return {
      title: game => (game && byGame.get(game.id)) || null,
      row: (game, id) => findGameRow(choiceGameRows(game, []), id) || rows.get(id) || null,
    };
  }

  // resolvePlay classifies the viable backends. The open catalog row is chosen
  // only when the household or the user actually picked that source.
  function resolvePlay(game, titles, picks, games, resolutionState, lookup) {
    if (resolutionState && resolutionState !== 'ready') {
      return { game, options: [], choice: { resolutionState } };
    }
    lookup = lookup || playLookup(titles, games);
    const title = lookup.title(game);
    const row = id => lookup.row(game, id);
    const options = titleOptionList(title).filter(option => {
      const found = row(option.source_game_id);
      return Boolean(found) && launchBlockReason(found) === '';
    });
    if (options.length > 1) {
      const saved = savedSourceGameID(title, game, picks, options);
      if (!saved) {
        return {
          game,
          options,
          choice: { needsChoice: true, choiceReason: 'This title can play in more than one way. Choose one.' },
        };
      }
      return { game: row(saved) || game, options, choice: {} };
    }
    if (options.length === 1) {
      return { game: row(options[0].source_game_id) || game, options, choice: {} };
    }
    return { game, options, choice: {} };
  }

  function playChoiceFor(game, titles, picks, games) {
    return resolvePlay(game, titles, picks, games).choice;
  }

  function cardSourceOffline(game) {
    return Boolean(game) && (game.state === 'missing' || game.root_online === false);
  }

  function cardSourceUnreadable(game) {
    return Boolean(game) && game.state === 'invalid' && game.root_online !== false;
  }

  // coverStatusLabel takes the card's resolvePlay result when the renderer
  // has one, so a card agrees with the play pane on Needs a choice (#424).
  function coverStatusLabel(game, play) {
    if (!play) return playAvailability(game).label;
    return playAvailability(play.game || game, play.choice).label;
  }

  function isSessionPlayingCard(session, game, sessionLive, sessionAuthority) {
    if (sessionAuthority !== undefined && sessionAuthority !== 'authoritative') return false;
    if (!session || session.state !== 'active' || !session.game_id || !game) return false;
    if (session.game_id === game.id) return true;
    if (Array.isArray(game.variants) && game.variants.some(item => item && item.id === session.game_id)) {
      return true;
    }
    return isSelectedGame(sessionLive || { id: session.game_id }, game);
  }

  function collectStateGames(state) {
    const games = [];
    if (state && state.selectedLiveGame) games.push(state.selectedLiveGame);
    (state && state.games ? state.games : []).forEach(game => games.push(game));
    for (const rail of (state && state.homeRails) || []) {
      for (const view of (rail && rail.gameViews) || []) {
        if (view && view.live) games.push(view.live);
      }
    }
    return games;
  }

  function findLiveGameInState(state, id) {
    if (!id || !state) return null;
    if (state.sessionLiveGame && state.sessionLiveGame.id === id) return state.sessionLiveGame;
    return collectStateGames(state).find(game => game && game.id === id) || null;
  }

  function groupedWallNeedsSessionHydration(state, sessionID) {
    return collectStateGames(state).some(game => game && game.group_key && game.id !== sessionID);
  }

  function cardTitle(game) {
    if (!game) return '';
    if (game.canonical_title) return game.canonical_title;
    return displayTitle(game.title);
  }

  const DUMP_PRERELEASE_FLAGS = Object.freeze(['beta', 'proto', 'sample', 'demo']);
  const DUMP_HACK_FLAGS = Object.freeze(['hack', 'unl']);
  const DUMP_FLAG_LABELS = Object.freeze({
    beta: 'Beta',
    proto: 'Proto',
    sample: 'Sample',
    demo: 'Demo',
    hack: 'Hack',
    unl: 'Unl',
  });

  function dumpFlagTokens(game) {
    return String((game && game.dump_flags) || '')
      .split(',')
      .map(token => token.trim().toLowerCase())
      .filter(Boolean);
  }

  function selectedDumpFlagTokens(game) {
    const tokens = new Set(dumpFlagTokens(game));
    const selected = [];
    const prerelease = DUMP_PRERELEASE_FLAGS.find(flag => tokens.has(flag));
    if (prerelease) selected.push(prerelease);
    const hack = DUMP_HACK_FLAGS.find(flag => tokens.has(flag));
    if (hack) selected.push(hack);
    return selected;
  }

  function dumpFlagLabels(game) {
    return selectedDumpFlagTokens(game).map(token => DUMP_FLAG_LABELS[token]);
  }

  function collectionLabels(game, collections) {
    const membership = Array.isArray(game && game.collections) ? game.collections : [];
    if (!membership.length) return [];
    const labels = [];
    for (const collection of Array.isArray(collections) ? collections : []) {
      if (!collection || !collection.id || !membership.includes(collection.id)) continue;
      const name = typeof collection.name === 'string' ? collection.name.trim() : '';
      if (!name) continue;
      labels.push(name);
    }
    return labels;
  }

  function sourceKindLabel(game) {
    const kind = game && typeof game.kind === 'string' ? game.kind.trim() : '';
    if (kind === 'zip') return 'ZIP';
    if (kind === 'raw') return 'ROM';
    return '';
  }

  function dumpIdentityFacts(game) {
    const facts = [];
    if (game && game.region) facts.push({ label: 'Region', value: regionLabel(game.region) });
    if (game && game.revision) facts.push({ label: 'Revision', value: `rev ${game.revision}` });
    if (game && game.dump_flags) {
      const known = new Set(Object.keys(DUMP_FLAG_LABELS));
      const extras = [];
      const seen = new Set();
      for (const token of dumpFlagTokens(game)) {
        if (known.has(token) || seen.has(token)) continue;
        seen.add(token);
        extras.push(token);
      }
      const value = [...dumpFlagLabels(game), ...extras].join(', ');
      if (value) facts.push({ label: 'Flags', value });
    }
    return facts;
  }

  function variantLabelText(game, keepMatchingTitle) {
    const title = game && typeof game.title === 'string' ? game.title.trim() : '';
    const canonical = game && typeof game.canonical_title === 'string' ? game.canonical_title.trim() : '';
    const parts = [];
    if (title && (keepMatchingTitle || title !== canonical)) parts.push(title);
    parts.push(...dumpIdentityFacts(game).map(fact => fact && fact.value).filter(Boolean));
    const kind = sourceKindLabel(game);
    if (kind) parts.push(kind);
    return parts.join(' · ') || title || 'Dump';
  }

  function variantLabel(game, variants) {
    const title = game && typeof game.title === 'string' ? game.title.trim() : '';
    const stripped = variantLabelText(game, false);
    const siblings = Array.isArray(variants) ? variants : [];
    const keepMatchingTitle = Boolean(title) && siblings.some(other => {
      if (!other || other === game) return false;
      if (game && game.id && other.id === game.id) return false;
      return variantLabelText(other, false) === stripped;
    });
    return variantLabelText(game, keepMatchingTitle);
  }

  function coverHoverMeta(game, view, play) {
    const bits = [systemLabel(game.system)];
    if (game && game.region) bits.push(regionLabel(game.region));
    const year = (game && game.year) || catalogYear(view);
    if (year && year !== '—') bits.push(year);
    bits.push(coverStatusLabel(game, play));
    return bits.join(' · ');
  }

  function launchBlockReason(game) {
    if (!game) return 'Select a game first.';
    if (game.ready_here === false) {
      const block = readyBlockCode(game);
      if (block === 'ensure_in_progress') return 'Still resolving whether this title can play here.';
      const mesh = meshUnavailableReason({ ready_block: block });
      if (mesh) return mesh;
      return 'This game isn’t ready to launch.';
    }
    if (game.launchable !== true) return 'This platform is browse-only on this host.';
    if (game.state === 'missing' || game.root_online !== true) return 'This game’s source is offline.';
    if (game.state === 'invalid') return 'This ROM can’t be read.';
    if (game.state !== 'available') return 'This game isn’t ready to launch.';
    if (game.package_unavailable === true) return 'Needs the installed core package';
    // Same expansion gates as Go Game.LaunchBlock, before firmware and ROM.
    if (typeof game.expansion_id === 'string' && game.expansion_id.trim() && game.expansion_ready !== true) {
      return 'Needs an expansion';
    }
    if (Array.isArray(game.slot_expansions) && game.slot_expansions.some(card => !card || card.ready !== true)) {
      return 'Needs an expansion';
    }
    if (game.firmware_required === true && game.firmware_ready !== true) {
      return game.rom_role === 'firmware'
        ? 'Required machine firmware is missing. Import it before Play.'
        : 'Coleco BIOS required. Choose a BIOS for this title before Play.';
    }
    if (game.rom_required === true && game.rom_ready !== true) return 'Needs a cartridge';
    if (game.video_required === true && game.video_ready !== true) return 'Needs a matching video part';
    if (game.placement === 'unresolved' || game.placement === 'fail_closed') {
      return 'This title cannot play on the current setup.';
    }
    return '';
  }

  function catalogGenre(view) {
    const presentation = view && view.presentation;
    if (presentation && !presentation.isFallback) {
      const genre = typeof presentation.genre === 'string' ? presentation.genre.trim() : '';
      if (genre && genre !== '—' && genre !== 'Unknown') return genre;
    }
    const live = view && view.live;
    const liveGenre = live && typeof live.genre === 'string' ? live.genre.trim() : '';
    if (!liveGenre || liveGenre === '—' || liveGenre === 'Unknown') return '';
    return liveGenre;
  }

  function catalogStudio(view) {
    const presentation = view && view.presentation;
    if (!presentation || presentation.isFallback) return '';
    const studio = typeof presentation.studio === 'string' ? presentation.studio.trim() : '';
    if (!studio || studio === '—' || studio === 'FogCast demo') return '';
    return studio;
  }

  function catalogPlayers(view) {
    const presentation = view && view.presentation;
    if (!presentation || presentation.isFallback) return '';
    const players = typeof presentation.players === 'string' ? presentation.players.trim() : '';
    if (!players || players === '—' || players === 'Unknown' || players === 'Unknown players') return '';
    if (/^\d+$/.test(players)) {
      const count = Number(players);
      return count === 1 ? '1 player' : `${count} players`;
    }
    const range = /^(\d+)[-–](\d+)$/.exec(players);
    if (range) return `${range[1]}–${range[2]} players`;
    return players;
  }

  function filterCatalogViews(views) {
    return (views || []).slice();
  }

  function catalogYear(view) {
    const presentation = view && view.presentation;
    if (presentation && !presentation.isFallback && /^\d{4}$/.test(presentation.year || '')) {
      return presentation.year;
    }
    const live = view && view.live;
    return live && /^\d{4}$/.test(live.year || '') ? live.year : '';
  }

  function catalogSummary(view) {
    const presentation = view && view.presentation;
    if (!presentation || presentation.isFallback) return '';
    const summary = typeof presentation.summary === 'string' ? presentation.summary.trim() : '';
    if (!summary || summary === '—') return '';
    return summary;
  }

  function sortCatalogViews(views, sort) {
    const copy = (views || []).slice();
    if (sort !== 'year' && sort !== 'system') return copy;
    copy.sort((left, right) => {
      if (sort === 'year') {
        const yearDelta = (catalogYear(right) || '').localeCompare(catalogYear(left) || '');
        if (yearDelta) return yearDelta;
      }
      if (sort === 'system') {
        const systemDelta = String(left.live && left.live.system || '').localeCompare(String(right.live && right.live.system || ''));
        if (systemDelta) return systemDelta;
      }
      return String(left.live && left.live.title || '').localeCompare(String(right.live && right.live.title || ''));
    });
    return copy;
  }

  function formatCatalogCount(visible, total) {
    const shown = Number(visible) || 0;
    const all = Number(total) || 0;
    const shownText = shown.toLocaleString('en-US');
    const allText = all.toLocaleString('en-US');
    return shown === all ? `${allText} games` : `${shownText} of ${allText} games`;
  }

  function parseCatalog(payload) {
    if (!payload || !Array.isArray(payload.games)) {
      throw createError('MALFORMED_RESPONSE', 'The local host returned an invalid catalog response.');
    }
    return Object.freeze(payload.games.map(snapshotLiveGame));
  }

  function parseDetail(payload, requestedID) {
    const detail = snapshotLiveGame(payload);
    if (detail.id !== requestedID) {
      throw createError('MALFORMED_RESPONSE', 'The local host returned invalid game detail.');
    }
    return detail;
  }

  function validOptionalString(payload, field) {
    return !Object.prototype.hasOwnProperty.call(payload, field)
      || payload[field] === undefined
      || payload[field] === null
      || typeof payload[field] === 'string';
  }

  const SESSION_STATE_ALLOWLIST = Object.freeze(['idle', 'launching', 'active', 'stopping', 'failed']);
  // Host catalog platforms (catalog.DefaultPlatforms), not protocol.System.
  const SESSION_SYSTEM_ALLOWLIST = Object.freeze(Object.keys(CATALOG_PLATFORM_LABELS));
  const INPUT_STATE_ALLOWLIST = Object.freeze(['detached', 'starting', 'attached', 'reconnecting', 'failed']);
  const INPUT_METRIC_FIELDS = Object.freeze([
    'frames_sent',
    'state_resyncs',
    'sequence_gaps',
    'releases',
    'capture_to_bridge_p95_ms',
    'bridge_to_uinput_p95_ms',
    'rtt_ms',
  ]);

  function malformedSession(message) {
    throw createError('MALFORMED_RESPONSE', message);
  }

  function own(payload, field) {
    return Object.prototype.hasOwnProperty.call(payload, field);
  }

  function requiredString(payload, field, message) {
    if (typeof payload[field] !== 'string' || !payload[field].trim()) malformedSession(message);
    return payload[field];
  }

  function optionalSessionString(payload, field, message) {
    if (!own(payload, field)) return undefined;
    if (typeof payload[field] !== 'string') malformedSession(message);
    return payload[field];
  }

  function parseSessionProgress(value) {
    if (!value || typeof value !== 'object' || Array.isArray(value)) {
      malformedSession('The local host returned an invalid session progress summary.');
    }
    return Object.freeze({
      stage: requiredString(value, 'stage', 'The local host returned an invalid session progress stage.'),
      message: requiredString(value, 'message', 'The local host returned an invalid session progress message.'),
    });
  }

  function parseSessionInput(value) {
    if (!value || typeof value !== 'object' || Array.isArray(value)) {
      malformedSession('The local host returned an invalid input summary.');
    }
    if (!INPUT_STATE_ALLOWLIST.includes(value.state)) malformedSession('The local host returned an invalid input state.');
    if (typeof value.ready !== 'boolean') malformedSession('The local host returned an invalid input readiness value.');
    const metrics = value.metrics;
    if (!metrics || typeof metrics !== 'object' || Array.isArray(metrics)) {
      malformedSession('The local host returned invalid input metrics.');
    }
    const normalizedMetrics = {};
    for (const field of INPUT_METRIC_FIELDS) {
      const metric = metrics[field];
      if (typeof metric !== 'number' || !Number.isFinite(metric) || metric < 0) {
        malformedSession('The local host returned invalid input metrics.');
      }
      normalizedMetrics[field] = metric;
    }
    if (typeof metrics.bridge_to_uinput_measurable !== 'boolean') {
      malformedSession('The local host returned invalid input measurement state.');
    }
    normalizedMetrics.bridge_to_uinput_measurable = metrics.bridge_to_uinput_measurable;
    if (own(metrics, 'shutdown_reason')) {
      if (typeof metrics.shutdown_reason !== 'string') malformedSession('The local host returned an invalid input shutdown reason.');
      normalizedMetrics.shutdown_reason = metrics.shutdown_reason;
    }
    return Object.freeze({
      state: value.state,
      ready: value.ready,
      metrics: Object.freeze(normalizedMetrics),
    });
  }

  function parseSession(payload) {
    if (!payload || typeof payload !== 'object' || Array.isArray(payload)) {
      malformedSession('The local host returned an invalid session response.');
    }
    if (!SESSION_STATE_ALLOWLIST.includes(payload.state)) {
      malformedSession('The local host returned an invalid session state.');
    }
    const active = payload.state === 'active';
    if (!active && (own(payload, 'game_id') || own(payload, 'system'))) {
      malformedSession('The local host returned private session identity for a non-active state.');
    }
    const gameID = active && own(payload, 'game_id')
      ? requiredString(payload, 'game_id', 'The local host returned an invalid session game ID.')
      : undefined;
    const system = active && own(payload, 'system')
      ? payload.system
      : undefined;
    if (system !== undefined && (typeof system !== 'string' || !SESSION_SYSTEM_ALLOWLIST.includes(system))) {
      malformedSession('The local host returned an invalid session system.');
    }
    const execution = optionalSessionString(payload, 'execution', 'The local host returned an invalid session execution.');
    const media = optionalSessionString(payload, 'media', 'The local host returned an invalid session media state.');
    const progress = own(payload, 'progress') ? parseSessionProgress(payload.progress) : undefined;
    const input = own(payload, 'input') ? parseSessionInput(payload.input) : undefined;
    const keyboardHID = active && sessionHasKeyboardHID(payload.core_package);
    const flightRaw = optionalSessionString(payload, 'flight_id', 'The local host returned an invalid session flight id.');
    const flightID = flightRaw && /^[0-9a-f]{8}-[0-9a-f]{4}-4[0-9a-f]{3}-[89ab][0-9a-f]{3}-[0-9a-f]{12}$/i.test(flightRaw)
      ? flightRaw.toLowerCase()
      : undefined;
    const result = { state: payload.state };
    if (gameID !== undefined) result.game_id = gameID;
    if (system !== undefined) result.system = system;
    if (execution !== undefined) result.execution = execution;
    if (media !== undefined) result.media = media;
    if (progress !== undefined) result.progress = progress;
    if (input !== undefined) result.input = input;
    if (flightID !== undefined) result.flight_id = flightID;
    if (keyboardHID) result.keyboard_hid = true;
    if (active && sessionHasMouse(payload.core_package)) {
      result.mouse_relative = true;
      result.mouse_binding = payload.core_package.package_id + ':' + payload.core_package.generation;
    }
    return Object.freeze(result);
  }

  // Both supported fes.computer minors retain the same input contracts.
  function supportedComputerABI(abi) {
    return Boolean(abi && abi.id === 'fes.computer' && abi.major === 1 && (abi.minor === 0 || abi.minor === 1));
  }
  function sessionHasKeyboardHID(core) {
    if (!core || typeof core !== 'object' || Array.isArray(core)) return false;
    const abi = core.abi;
    if (!supportedComputerABI(abi)) return false;
    return Array.isArray(core.active_interfaces) && core.active_interfaces.some(contract =>
      contract && contract.id === 'fes.keyboard.hid' && contract.major === 1 && contract.minor === 0);
  }

  function sessionHasMouse(core) {
    return Boolean(core && supportedComputerABI(core.abi) &&
      /^[a-f0-9]{64}$/.test(core.package_id) && Number.isSafeInteger(core.generation) && core.generation > 0 &&
      Array.isArray(core.active_interfaces) && core.active_interfaces.some(c => c && c.id === 'fes.mouse.relative' && c.major === 1 && c.minor === 0));
  }

  function mouseEventRequest(dx, dy, buttons) {
    return { path: '/api/v1/session/input/event', options: { method: 'POST', headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify({event: {Player: 0, Device: 2, Kind: 4, Action: 3, Code: buttons, Value: (dx & 65535) | ((dy & 65535) << 16)}}) }};
  }

  function sessionViewState(session) {
    if (!session) return 'idle';
    if (session.state === 'launching') return 'loading';
    if (session.state === 'stopping') return 'stopping';
    if (session.state === 'failed') return 'error';
    return session.state;
  }

  function sessionRequest() {
    return { path: '/api/v1/session', options: { method: 'GET' } };
  }

  // Empty body is the explicit user Stop: idle cleanup releases the kit lease.
  // Tenfoot rooms Soft-stop sends {"retain_lease":true} instead.
  function stopRequest(stamp) {
    const options = { method: 'POST' };
    const headers = stampHeaders(stamp);
    if (Object.keys(headers).length) options.headers = headers;
    return { path: '/api/v1/session/stop', options };
  }

  function uiEventRequest(kind, detail, stamp) {
    const clocks = stamp || clientStamp();
    const payload = {
      ts_utc: clocks.ts_utc,
      mono_ms: clocks.mono_ms,
      layer: 'ui',
      kind,
      severity: 'ok',
      detail: detail && typeof detail === 'object' ? detail : {},
    };
    if (clocks.flight_id) payload.flight_id = clocks.flight_id;
    return {
      path: '/api/v1/debug/ui-events',
      options: {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify(payload),
      },
    };
  }

  function attachInputRequest() {
    return { path: '/api/v1/session/input/attach', options: { method: 'POST' } };
  }

  function detachInputRequest() {
    return { path: '/api/v1/session/input/detach', options: { method: 'POST' } };
  }

  // KeyboardEvent.code to USB HID Keyboard/Keypad usage (page 0x07). Only
  // usages 0x04..0x7f and the modifiers 0xe0..0xe7 fit fes.keyboard.hid 1.0.
  // The browser forwards physical keys; the core maps every character.
  const HID_KEY_CODE_BASE = 0x1000;
  const HID_USAGE_BY_CODE = (() => {
    const table = {
      Enter: 0x28, Escape: 0x29, Backspace: 0x2a, Tab: 0x2b, Space: 0x2c, Minus: 0x2d, Equal: 0x2e,
      BracketLeft: 0x2f, BracketRight: 0x30, Backslash: 0x31, IntlHash: 0x32, Semicolon: 0x33, Quote: 0x34,
      Backquote: 0x35, Comma: 0x36, Period: 0x37, Slash: 0x38, CapsLock: 0x39, PrintScreen: 0x46,
      ScrollLock: 0x47, Pause: 0x48, Insert: 0x49, Home: 0x4a, PageUp: 0x4b, Delete: 0x4c, End: 0x4d,
      PageDown: 0x4e, ArrowRight: 0x4f, ArrowLeft: 0x50, ArrowDown: 0x51, ArrowUp: 0x52, NumLock: 0x53,
      NumpadDivide: 0x54, NumpadMultiply: 0x55, NumpadSubtract: 0x56, NumpadAdd: 0x57, NumpadEnter: 0x58,
      NumpadDecimal: 0x63, IntlBackslash: 0x64, ContextMenu: 0x65, NumpadEqual: 0x67,
      ControlLeft: 0xe0, ShiftLeft: 0xe1, AltLeft: 0xe2, MetaLeft: 0xe3,
      ControlRight: 0xe4, ShiftRight: 0xe5, AltRight: 0xe6, MetaRight: 0xe7,
    };
    for (let i = 0; i < 26; i += 1) table['Key' + String.fromCharCode(65 + i)] = 0x04 + i;
    for (let i = 1; i <= 9; i += 1) table['Digit' + i] = 0x1e + i - 1;
    table.Digit0 = 0x27;
    for (let i = 1; i <= 12; i += 1) table['F' + i] = 0x3a + i - 1;
    for (let i = 13; i <= 24; i += 1) table['F' + i] = 0x68 + i - 13;
    for (let i = 1; i <= 9; i += 1) table['Numpad' + i] = 0x59 + i - 1;
    table.Numpad0 = 0x62;
    return Object.freeze(table);
  })();

  function hidUsageForCode(code) {
    const usage = typeof code === 'string' && own(HID_USAGE_BY_CODE, code) ? HID_USAGE_BY_CODE[code] : 0;
    return Number.isInteger(usage) ? usage : 0;
  }

  function keyboardHIDEventRequest(usage, down) {
    return {
      path: '/api/v1/session/input/event',
      options: {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({ event: { Player: 0, Device: 0, Kind: 0, Action: down ? 1 : 0, Code: HID_KEY_CODE_BASE + usage, Value: 0 } }),
      },
    };
  }

  function validateLaunchSuccess(payload, requestedID) {
    let session;
    try {
      session = parseSession(payload);
    } catch (_) {
      throw createError('MALFORMED_RESPONSE', 'The local host returned an invalid launch response.');
    }
    if (session.state !== 'active' || (session.game_id !== undefined && session.game_id !== requestedID)) {
      throw createError('MALFORMED_RESPONSE', 'The local host returned an invalid launch response.');
    }
    return session;
  }

  function validateStopSuccess(payload) {
    let session;
    try {
      session = parseSession(payload);
    } catch (_) {
      throw createError('MALFORMED_RESPONSE', 'The local host returned an invalid stop response.');
    }
    if (session.state !== 'idle') {
      throw createError('MALFORMED_RESPONSE', 'The local host returned an invalid stop response.');
    }
    return session;
  }

  function validateInputMutationSuccess(payload) {
    let session;
    try {
      session = parseSession(payload);
    } catch (_) {
      throw createError('MALFORMED_RESPONSE', 'The local host returned an invalid input response.');
    }
    if (!session.input) {
      throw createError('MALFORMED_RESPONSE', 'The local host returned an invalid input response.');
    }
    return session;
  }

  async function request(fetchImpl, path, options) {
    let response;
    try {
      response = await fetchImpl(path, options);
    } catch (_) {
      throw createError('REQUEST_FAILED', 'The local request could not be completed.');
    }
    if (!response) {
      throw createError('REQUEST_FAILED', 'The local request could not be completed.');
    }
    if (typeof response.json !== 'function') {
      if (response.ok) throw createError('MALFORMED_RESPONSE', 'The local host returned an invalid response.');
      throw safeError(response, null);
    }
    let payload;
    let parsed = true;
    try {
      payload = await response.json();
    } catch (_) {
      parsed = false;
    }
    if (!response.ok) throw safeError(response, parsed ? payload : null);
    if (!parsed) throw createError('MALFORMED_RESPONSE', 'The local host returned an invalid response.');
    return payload;
  }

  function privacyMessage(error, fallback) {
    if (error && (error.code === 'TARGET_UNAVAILABLE' || error.code === 'MISTER_UNAVAILABLE')) {
      return 'The local target is unavailable. Check the development connection and retry.';
    }
    return boundedMessage(error && error.message, fallback, 240);
  }

  function boundedPresentationText(value, limit) {
    if (typeof value !== 'string' && typeof value !== 'number') return null;
    const text = String(value).trim();
    return text.length <= limit ? text : null;
  }

  function presentationField(value, fallback, limit) {
    const text = boundedPresentationText(value, limit);
    if (text === null) return null;
    return text || fallback;
  }

  function freezePresentation(value) {
    const result = {
      summary: value.summary,
      year: value.year,
      genre: value.genre,
      studio: value.studio,
      players: value.players,
      isFallback: value.isFallback,
      metadataState: value.metadataState || (value.isFallback ? 'fallback_offline' : 'ready'),
    };
    if (value.cover !== undefined) {
      result.cover = Object.freeze({
        palette: value.cover.palette,
        treatment: value.cover.treatment,
      });
    }
    if (value.backdrop !== undefined) {
      result.backdrop = Object.freeze({
        palette: value.backdrop.palette,
        treatment: value.backdrop.treatment,
      });
    }
    if (value.coverArtworkHandle !== undefined) result.coverArtworkHandle = value.coverArtworkHandle;
    if (value.backdropArtworkHandle !== undefined) result.backdropArtworkHandle = value.backdropArtworkHandle;
    if (value.logoHandle !== undefined) result.logoHandle = value.logoHandle;
    if (value.marqueeHandle !== undefined) result.marqueeHandle = value.marqueeHandle;
    if (value.videoHandle !== undefined) result.videoHandle = value.videoHandle;
    if (value.screenshotHandles !== undefined) result.screenshotHandles = value.screenshotHandles;
    if (value.attribution !== undefined) result.attribution = value.attribution;
    return Object.freeze(result);
  }

  function fallbackPresentation(metadataState = 'fallback_offline') {
    return freezePresentation({ ...PRESENTATION_FALLBACK, metadataState });
  }

  function trustedPresentation(value) {
    try {
      if (!value || typeof value !== 'object' || Array.isArray(value)) return fallbackPresentation();
      const cover = value.cover;
      const backdrop = value.backdrop;
      const coverPalette = cover && cover.palette;
      const coverTreatment = cover && cover.treatment;
      const backdropPalette = backdrop && backdrop.palette;
      const backdropTreatment = backdrop && backdrop.treatment;
      const summary = value.summary;
      const year = value.year;
      const genre = value.genre;
      const studio = value.studio;
      const players = value.players;
      const isFallback = value.isFallback;
      const coverArtworkHandle = value.coverArtworkHandle;
      const backdropArtworkHandle = value.backdropArtworkHandle;
      const logoHandle = value.logoHandle;
      const marqueeHandle = value.marqueeHandle;
      const videoHandle = value.videoHandle;
      const screenshotHandles = value.screenshotHandles;
      const attribution = value.attribution;
      const metadataState = value.metadataState || (isFallback ? 'fallback_offline' : 'ready');
      const artworkStyleRequired = Boolean(isFallback && cover && backdrop);
      const validHandle = handle => handle === undefined || (typeof handle === 'string' && ARTWORK_HANDLE_PATTERN.test(handle));
      const validHandleList = list => list === undefined || (Array.isArray(list) && list.every(item => typeof item === 'string' && ARTWORK_HANDLE_PATTERN.test(item)));
      if (
        typeof isFallback !== 'boolean'
        || !PRESENTATION_STATE_ALLOWLIST.includes(metadataState)
        || (artworkStyleRequired && (
          typeof cover !== 'object' || Array.isArray(cover)
          || typeof backdrop !== 'object' || Array.isArray(backdrop)
          || typeof coverPalette !== 'string'
          || typeof coverTreatment !== 'string'
          || typeof backdropPalette !== 'string'
          || typeof backdropTreatment !== 'string'
          || !PALETTE_ALLOWLIST.includes(coverPalette)
          || !PALETTE_ALLOWLIST.includes(backdropPalette)
          || !TREATMENT_ALLOWLIST.includes(coverTreatment)
          || !TREATMENT_ALLOWLIST.includes(backdropTreatment)
        ))
        || (!isFallback && (cover !== undefined || backdrop !== undefined))
        || (isFallback && !artworkStyleRequired && (cover !== undefined || backdrop !== undefined))
        || (!isFallback && !['ready', 'ready_artwork_error'].includes(metadataState))
        || (isFallback && !metadataState.startsWith('fallback_'))
        || !validHandle(coverArtworkHandle)
        || !validHandle(backdropArtworkHandle)
        || !validHandle(logoHandle)
        || !validHandle(marqueeHandle)
        || !validHandle(videoHandle)
        || !validHandleList(screenshotHandles)
        || (attribution !== undefined && (typeof attribution !== 'string' || !boundedPresentationText(attribution, 120)))
      ) return fallbackPresentation();
      if ([summary, year, genre, studio, players].some(item => typeof item !== 'string')) {
        return fallbackPresentation();
      }
      const text = {
        summary: isFallback
          ? presentationField(summary, PRESENTATION_FALLBACK.summary, PRESENTATION_TEXT_LIMITS.summary)
          : boundedPresentationText(summary, PRESENTATION_TEXT_LIMITS.summary),
        year: isFallback
          ? presentationField(year, PRESENTATION_FALLBACK.year, PRESENTATION_TEXT_LIMITS.year)
          : boundedPresentationText(year, PRESENTATION_TEXT_LIMITS.year),
        genre: isFallback
          ? presentationField(genre, PRESENTATION_FALLBACK.genre, PRESENTATION_TEXT_LIMITS.genre)
          : boundedPresentationText(genre, PRESENTATION_TEXT_LIMITS.genre),
        studio: isFallback
          ? presentationField(studio, PRESENTATION_FALLBACK.studio, PRESENTATION_TEXT_LIMITS.studio)
          : boundedPresentationText(studio, PRESENTATION_TEXT_LIMITS.studio),
        players: isFallback
          ? presentationField(players, PRESENTATION_FALLBACK.players, PRESENTATION_TEXT_LIMITS.players)
          : boundedPresentationText(players, PRESENTATION_TEXT_LIMITS.players),
      };
      if (Object.values(text).some(item => item === null)) return fallbackPresentation();
      return freezePresentation({
        ...(artworkStyleRequired ? {
          cover: { palette: coverPalette, treatment: coverTreatment },
          backdrop: { palette: backdropPalette, treatment: backdropTreatment },
        } : {}),
        ...text,
        isFallback,
        metadataState,
        coverArtworkHandle,
        backdropArtworkHandle,
        logoHandle,
        marqueeHandle,
        videoHandle,
        screenshotHandles: screenshotHandles ? Object.freeze(screenshotHandles.slice()) : undefined,
        attribution,
      });
    } catch (_) {
      return fallbackPresentation();
    }
  }

  function optionalArtworkHandle(value) {
    if (value === undefined || value === null || value === '') return undefined;
    return typeof value === 'string' && ARTWORK_HANDLE_PATTERN.test(value) ? value : undefined;
  }

  function localMediaFrom(payload) {
    const presentation = payload && payload.presentation;
    if (!presentation || typeof presentation !== 'object' || Array.isArray(presentation)) return {};
    const extra = {};
    const coverArtworkHandle = optionalArtworkHandle(presentation.cover_artwork_id);
    const backdropArtworkHandle = optionalArtworkHandle(presentation.backdrop_artwork_id);
    const logoHandle = optionalArtworkHandle(presentation.logo_id);
    const marqueeHandle = optionalArtworkHandle(presentation.marquee_id);
    const videoHandle = optionalArtworkHandle(presentation.video_id);
    const screenshots = Array.isArray(presentation.screenshot_ids)
      ? presentation.screenshot_ids.map(optionalArtworkHandle).filter(Boolean).slice(0, 8)
      : [];
    if (coverArtworkHandle) extra.coverArtworkHandle = coverArtworkHandle;
    if (backdropArtworkHandle) extra.backdropArtworkHandle = backdropArtworkHandle;
    if (logoHandle) extra.logoHandle = logoHandle;
    if (marqueeHandle) extra.marqueeHandle = marqueeHandle;
    if (videoHandle) extra.videoHandle = videoHandle;
    if (screenshots.length) extra.screenshotHandles = Object.freeze(screenshots);
    return extra;
  }

  function withLocalMedia(base, payload) {
    return freezePresentation({ ...base, ...localMediaFrom(payload) });
  }

  function acceptedAttribution(value) {
    return (value.provider === 'igdb' && value.label === 'Data from IGDB.com')
      || (value.provider === 'launchbox' && value.label === 'Data from LaunchBox Games Database');
  }

  function parsePresentation(payload, game) {
    const fallback = state => fallbackPresentation(state);
    try {
      if (!payload || typeof payload !== 'object' || Array.isArray(payload)) return fallback();
      if (!game || typeof game.id !== 'string' || !GAME_ID_PATTERN.test(game.id) || payload.game_id !== game.id) return fallback('fallback_malformed');
      const stateMap = {
        disabled: 'fallback_disabled',
        unconfigured: 'fallback_unconfigured',
        no_match: 'fallback_no_match',
        ambiguous: 'fallback_ambiguous',
        offline: 'fallback_offline',
      };
      if (Object.prototype.hasOwnProperty.call(stateMap, payload.state)) {
        return withLocalMedia(fallback(stateMap[payload.state]), payload);
      }
      if (payload.state !== 'ready') return withLocalMedia(fallback('fallback_malformed'), payload);
      if (!payload.presentation || typeof payload.presentation !== 'object' || Array.isArray(payload.presentation)) {
        return fallback('fallback_malformed');
      }
      const local = localMediaFrom(payload);
      if (!payload.attribution || typeof payload.attribution !== 'object' || Array.isArray(payload.attribution)
        || !acceptedAttribution(payload.attribution)) {
        if (local.coverArtworkHandle || local.backdropArtworkHandle || local.videoHandle || local.logoHandle || local.marqueeHandle) {
          return freezePresentation({
            ...fallback('fallback_offline'),
            ...local,
          });
        }
        return fallback('fallback_malformed');
      }
      const value = {
        summary: payload.presentation.summary,
        year: payload.presentation.year,
        genre: payload.presentation.genre,
        studio: payload.presentation.studio,
        players: payload.presentation.players,
        isFallback: false,
        metadataState: 'ready',
        coverArtworkHandle: optionalArtworkHandle(payload.presentation.cover_artwork_id),
        backdropArtworkHandle: optionalArtworkHandle(payload.presentation.backdrop_artwork_id),
        logoHandle: local.logoHandle,
        marqueeHandle: local.marqueeHandle,
        videoHandle: local.videoHandle,
        screenshotHandles: local.screenshotHandles,
        attribution: payload.attribution.label,
      };
      return trustedPresentation(value);
    } catch (_) {
      return fallback('fallback_malformed');
    }
  }

  function restrictedMetadataInput(game) {
    return Object.freeze({
      id: game.id,
      title: game.title,
      system: game.system,
    });
  }

  function launcherGame(game, metadataAdapter) {
    let presentation;
    try {
      const input = restrictedMetadataInput(game);
      if (metadataAdapter && typeof metadataAdapter.metadataFor === 'function') {
        presentation = metadataAdapter.metadataFor(input);
      } else if (metadataAdapter && typeof metadataAdapter.toLauncherGame === 'function') {
        const result = metadataAdapter.toLauncherGame(input);
        presentation = result && typeof result === 'object' && Object.prototype.hasOwnProperty.call(result, 'presentation')
          ? result.presentation
          : result;
      }
    } catch (_) {
      presentation = undefined;
    }
    return Object.freeze({
      live: game,
      presentation: overlayLiveCover(game, trustedPresentation(presentation)),
    });
  }

  function overlayLiveCover(game, presentation) {
    if (!game || !game.cover || (presentation && presentation.coverArtworkHandle)) return presentation;
    if (!ARTWORK_HANDLE_PATTERN.test(game.cover)) return presentation;
    return freezePresentation({ ...presentation, coverArtworkHandle: game.cover });
  }

  function catalogViewState(state) {
    if (state.catalogState === 'loading') return 'loading';
    if (state.catalogState === 'catalog_error') return 'catalog_error';
    if (state.libraryView === 'home' && Number(state.homeRailFailures) > 0 && !(state.homeRails && state.homeRails.length)) {
      return 'catalog_error';
    }
    if (state.games.length === 0) {
      if (state.libraryView === 'home') return 'empty';
      return state.query ? 'no_matches' : 'empty';
    }
    return 'populated';
  }

  const api = Object.freeze({
    PALETTE_ALLOWLIST,
    TREATMENT_ALLOWLIST,
    PRESENTATION_TEXT_LIMITS,
    PRESENTATION_FALLBACK,
    PRESENTATION_STATE_ALLOWLIST,
    gamesPath,
    gameDetailPath,
    GAME_ID_PATTERN,
    ARTWORK_HANDLE_PATTERN,
    WALL_WINDOW,
    HOME_RAIL_LIMIT,
    HOME_CUSTOM_RAIL_CAP,
    HOME_SMART_RAILS,
    collectionFetchSort,
    catalogSortOverridden,
    catalogEffectiveSort,
    catalogSortOverrideLabel,
    catalogSortControlHidden,
    HOME_LAUNCH_RECONCILE_RAILS,
    MAX_ATTRACT_IDLE_SECONDS,
    MAX_ATTRACT_IDLE_MS,
    RESERVED_COLLECTION_IDS,
    collectionIDFromName,
    uniqueCollectionID,
    parseCollection,
    parseCollectionList,
    presentationPath,
    artworkPath,
    mediaPath,
    clientStamp,
    stampHeaders,
    launchRequest,
    launchStatus,
    isSelectedGame,
    presentationIdentity,
    samePresentationIdentity,
    detailHeading,
    boundedMessage,
    createError,
    safeError,
    errorSnapshot,
    CONNECTION_STATES,
    parseConnection,
    connectionPresentation,
    primitiveSnapshotValue,
    snapshotLiveGame,
    optionalCatalogText,
    CATALOG_REGIONS,
    DUMP_REGION_TOKENS,
    DUMP_REGION_LABELS,
    catalogDumpRegions,
    regionLabel,
    catalogRegion,
    dumpSuffix,
    displayTitle,
    CATALOG_PLATFORM_LABELS,
    systemLabel,
    sourceLabel,
    meshUnavailableReason,
    readyBlockCode,
    playAvailability,
    titlesPath,
    editionPreferencesPath,
    parseLibraryTitles,
    titleOptionList,
    choiceGameRows,
    findGameRow,
    viableTitleOptions,
    titleForPreference,
    titleForGame,
    backendOptionLabel,
    canonicalEditionQuery,
    savedSourceGameID,
    playLookup,
    resolvePlay,
    playChoiceFor,
    cardSourceOffline,
    cardSourceUnreadable,
    coverStatusLabel,
    isSessionPlayingCard,
    collectStateGames,
    findLiveGameInState,
    groupedWallNeedsSessionHydration,
    cardTitle,
    DUMP_PRERELEASE_FLAGS,
    DUMP_HACK_FLAGS,
    DUMP_FLAG_LABELS,
    dumpFlagTokens,
    selectedDumpFlagTokens,
    dumpFlagLabels,
    collectionLabels,
    sourceKindLabel,
    dumpIdentityFacts,
    variantLabelText,
    variantLabel,
    coverHoverMeta,
    launchBlockReason,
    catalogGenre,
    catalogStudio,
    catalogPlayers,
    filterCatalogViews,
    catalogYear,
    catalogSummary,
    sortCatalogViews,
    formatCatalogCount,
    parseCatalog,
    parseDetail,
    validOptionalString,
    SESSION_STATE_ALLOWLIST,
    SESSION_SYSTEM_ALLOWLIST,
    INPUT_STATE_ALLOWLIST,
    INPUT_METRIC_FIELDS,
    malformedSession,
    own,
    requiredString,
    optionalSessionString,
    parseSessionProgress,
    parseSessionInput,
    parseSession,
    supportedComputerABI,
    sessionHasKeyboardHID,
    sessionHasMouse,
    mouseEventRequest,
    sessionViewState,
    sessionRequest,
    stopRequest,
    uiEventRequest,
    attachInputRequest,
    detachInputRequest,
    HID_KEY_CODE_BASE,
    HID_USAGE_BY_CODE,
    hidUsageForCode,
    keyboardHIDEventRequest,
    validateLaunchSuccess,
    validateStopSuccess,
    validateInputMutationSuccess,
    request,
    privacyMessage,
    boundedPresentationText,
    presentationField,
    freezePresentation,
    fallbackPresentation,
    trustedPresentation,
    optionalArtworkHandle,
    localMediaFrom,
    withLocalMedia,
    acceptedAttribution,
    parsePresentation,
    restrictedMetadataInput,
    launcherGame,
    overlayLiveCover,
    catalogViewState,
  });
  root.FogCastAppModel = api;
  if (typeof module !== 'undefined' && module.exports) module.exports = api;
})(globalThis);
