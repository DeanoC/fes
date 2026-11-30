'use strict';

(function installFogCastApp(root) {
  const model = root.FogCastAppModel
    || (typeof require === 'function' ? require('./ui_app_model.js') : null);
  const appController = root.FogCastAppController
    || (typeof require === 'function' ? require('./ui_app_controller.js') : null);
  const {
    gamesPath,
    gameDetailPath,
    ARTWORK_HANDLE_PATTERN,
    WALL_WINDOW,
    collectionFetchSort,
    catalogSortOverridden,
    catalogEffectiveSort,
    catalogSortOverrideLabel,
    catalogSortControlHidden,
    MAX_ATTRACT_IDLE_MS,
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
    detailHeading,
    boundedMessage,
    parseConnection,
    connectionPresentation,
    catalogDumpRegions,
    regionLabel,
    catalogRegion,
    displayTitle,
    systemLabel,
    sourceLabel,
    playAvailability,
    titlesPath,
    parseLibraryTitles,
    backendOptionLabel,
    playLookup,
    resolvePlay,
    playChoiceFor,
    cardSourceOffline,
    cardSourceUnreadable,
    coverStatusLabel,
    isSessionPlayingCard,
    findLiveGameInState,
    cardTitle,
    dumpFlagLabels,
    collectionLabels,
    sourceKindLabel,
    dumpIdentityFacts,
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
    parseSession,
    mouseEventRequest,
    sessionViewState,
    sessionRequest,
    stopRequest,
    uiEventRequest,
    attachInputRequest,
    detachInputRequest,
    hidUsageForCode,
    keyboardHIDEventRequest,
    privacyMessage,
    fallbackPresentation,
    parsePresentation,
    catalogViewState,
  } = model;
  const { createAppController } = appController;

  const api = Object.freeze({
    gamesPath,
    gameDetailPath,
    presentationPath,
    artworkPath,
    mediaPath,
    parsePresentation,
    launchRequest,
    clientStamp,
    stampHeaders,
    uiEventRequest,
    sessionRequest,
    stopRequest,
    attachInputRequest,
    detachInputRequest,
    hidUsageForCode,
    keyboardHIDEventRequest,
    mouseEventRequest,
    parseSession,
    sessionViewState,
    launchStatus,
    isSelectedGame,
    detailHeading,
    catalogViewState,
    createAppController,
    parseConnection,
    connectionPresentation,
    catalogRegion,
    catalogGenre,
    catalogStudio,
    catalogPlayers,
    catalogYear,
    catalogSummary,
    filterCatalogViews,
    sortCatalogViews,
    formatCatalogCount,
    fallbackPresentation,
    displayTitle,
    cardTitle,
    variantLabel,
    dumpIdentityFacts,
    sourceKindLabel,
    dumpFlagLabels,
    collectionLabels,
    coverHoverMeta,
    coverStatusLabel,
    cardSourceOffline,
    cardSourceUnreadable,
    isSessionPlayingCard,
    findLiveGameInState,
    regionLabel,
    catalogDumpRegions,
    systemLabel,
    sourceLabel,
    playAvailability,
    launchBlockReason,
    titlesPath,
    parseLibraryTitles,
    playChoiceFor,
    playLookup,
    resolvePlay,
    collectionIDFromName,
    uniqueCollectionID,
    parseCollection,
    parseCollectionList,
    collectionFetchSort,
    catalogSortOverridden,
    catalogEffectiveSort,
    catalogSortOverrideLabel,
    catalogSortControlHidden,
  });
  root.FogCastApp = api;
  if (typeof module !== 'undefined' && module.exports) module.exports = api;

  if (typeof document === 'undefined') return;

  let state;
  let controller;
  let keyboardPane = 'rail';
  let homeFocus = { rail: 0, card: 0 };
  let settingsReturnPane = 'rail';
  let collectionEditor = null;
  let forceKeyboardRestore = false;
  let settingsGeneration = 0;
  let settingsCleanGeneration = 0;
  let settingsLoadToken = 0;
  const settingsTouched = new Set();
  // Library ids and target names the user removed while a settings GET was
  // held. A held GET keeps them out of the merged rows (#448).
  const settingsRemovedRows = { libraries: new Set(), targets: new Set() };
  let settingsSelectedTargetRow = null;
  let searchTimer = null;
  let attractIdleHydrated = false;
  let gameActionsMenu = { open: false, gameId: '', pane: 'grid', home: null };

  const nodes = {
    health: document.getElementById('health'),
    search: document.getElementById('game-search'),
    refresh: document.getElementById('refresh-catalog'),
    systemFilter: document.getElementById('filter-system'),
    regionFilter: document.getElementById('filter-region'),
    genreFilter: document.getElementById('filter-genre'),
    yearFilter: document.getElementById('filter-year'),
    sortFilter: document.getElementById('catalog-sort'),
    sortFilterLabel: document.getElementById('catalog-sort-label'),
    sortFilterWrap: document.getElementById('catalog-sort-filter'),
    hidePrerelease: document.getElementById('filter-hide-prerelease'),
    hideHacks: document.getElementById('filter-hide-hacks'),
    availabilityFilter: document.getElementById('filter-availability'),
    count: document.getElementById('catalog-count'),
    layoutGroup: document.getElementById('catalog-layout'),
    layoutCover: document.getElementById('layout-cover'),
    layoutList: document.getElementById('layout-list'),
    catalog: document.getElementById('catalog'),
    status: document.getElementById('catalog-status'),
    list: document.getElementById('catalog-list'),
    actions: document.getElementById('catalog-actions'),
    detail: document.getElementById('detail'),
    detailContent: document.getElementById('detail-content'),
    launchActions: document.getElementById('launch-actions'),
    launchStatus: document.getElementById('launch-status'),
    sessionPanel: document.getElementById('session-panel'),
    sessionPreview: document.getElementById('session-preview'),
    sessionPreviewImage: document.getElementById('session-preview-image'),
    sessionStatus: document.getElementById('session-status'),
    sessionDetails: document.getElementById('session-details'),
    sessionActions: document.getElementById('session-actions'),
    sessionMessage: document.getElementById('session-message'),
    navHome: document.getElementById('nav-home'),
    navAll: document.getElementById('nav-all'),
    navFavorites: document.getElementById('nav-favorites'),
    navRecents: document.getElementById('nav-recents'),
    navContinue: document.getElementById('nav-continue'),
    navUnplayed: document.getElementById('nav-unplayed'),
    navRecentlyAdded: document.getElementById('nav-recently-added'),
    collectionList: document.getElementById('collection-list'),
    createCollection: document.getElementById('create-collection'),
    collectionNameLabel: document.getElementById('collection-name-label'),
    collectionName: document.getElementById('collection-name'),
    saveCollection: document.getElementById('save-collection'),
    renameCollection: document.getElementById('rename-collection'),
    deleteCollection: document.getElementById('delete-collection'),
    platformList: document.getElementById('platform-list'),
    attract: document.getElementById('attract'),
    attractTitle: document.getElementById('attract-title'),
    attractStage: document.getElementById('attract-stage'),
    openSettings: document.getElementById('open-settings'),
    settings: document.getElementById('settings'),
    settingsAttractIdle: document.getElementById('settings-attract-idle'),
    settingsPreferredRegions: document.getElementById('settings-preferred-regions'),
    settingsVideoProfile: document.getElementById('settings-video-profile'),
    settingsLibraries: document.getElementById('settings-libraries'),
    addLibrary: document.getElementById('add-library'),
    settingsTargets: document.getElementById('settings-targets'),
    addTarget: document.getElementById('add-target'),
    settingsSelectedTarget: document.getElementById('settings-selected-target'),
    settingsHostHealth: document.getElementById('settings-host-health'),
    settingsMessage: document.getElementById('settings-message'),
    saveSettings: document.getElementById('save-settings'),
    closeSettings: document.getElementById('close-settings'),
    gameActions: document.getElementById('game-actions-menu'),
  };

  function element(tag, className, text) {
    const result = document.createElement(tag);
    if (className) result.className = className;
    if (text !== undefined) result.textContent = String(text);
    return result;
  }

  function gameActionsMenuNode() {
    if (nodes.gameActions) return nodes.gameActions;
    const existing = typeof document.getElementById === 'function'
      ? document.getElementById('game-actions-menu')
      : null;
    if (existing) {
      nodes.gameActions = existing;
      return existing;
    }
    const menu = element('div', 'game-actions-menu');
    menu.id = 'game-actions-menu';
    menu.hidden = true;
    menu.setAttribute('role', 'menu');
    menu.setAttribute('aria-label', 'Game actions');
    nodes.gameActions = menu;
    if (document.body && typeof document.body.appendChild === 'function') {
      document.body.appendChild(menu);
    }
    return menu;
  }

  function gameActionsMenuIsOpen() {
    const menu = nodes.gameActions || (typeof document.getElementById === 'function'
      ? document.getElementById('game-actions-menu')
      : null);
    return Boolean(gameActionsMenu.open && menu && menu.hidden === false);
  }

  function isGameActionsMenuTarget(target) {
    let node = target;
    while (node) {
      if (node === nodes.gameActions
        || node.id === 'game-actions-menu'
        || String(node.className || '').includes('game-actions-menu')
        || String(node.className || '').includes('game-actions-item')) {
        return true;
      }
      node = node.parentNode;
    }
    return false;
  }

  function closestGameCard(node) {
    let current = node;
    while (current) {
      if (String(current.className || '').includes('game-card')
        && typeof current.getAttribute === 'function'
        && current.getAttribute('data-game-id')) {
        return current;
      }
      current = current.parentNode;
    }
    return null;
  }

  function paneForGameCard(card) {
    let node = card;
    while (node) {
      if (String(node.className || '').includes('home-rail-track')
        || (typeof node.getAttribute === 'function' && node.getAttribute('data-home-track'))) {
        return 'home';
      }
      node = node.parentNode;
    }
    return catalogPane();
  }

  function gameFromCard(card) {
    const id = card && typeof card.getAttribute === 'function' ? card.getAttribute('data-game-id') : '';
    if (!id) return null;
    if (state.selectedLiveGame && state.selectedLiveGame.id === id) return state.selectedLiveGame;
    return (state.games || []).find(item => item && item.id === id) || null;
  }

  function gameActionsMenuItems() {
    const menu = gameActionsMenuNode();
    const children = menu && menu.children ? Array.from(menu.children) : [];
    return children.filter(child => String(child.className || '').includes('game-actions-item'));
  }

  function homeCoordForCard(card) {
    const tracks = homeRailTracks();
    for (let rail = 0; rail < tracks.length; rail += 1) {
      const cards = cardsInTrack(tracks[rail]);
      const index = cards.indexOf(card);
      if (index >= 0) return { rail, card: index };
    }
    return null;
  }

  function originatingGameCard(origin) {
    const source = origin || gameActionsMenu;
    if (source.pane === 'home' && source.home) {
      homeFocus = { rail: source.home.rail, card: source.home.card };
      return selectedHomeCardNode();
    }
    const selected = selectedCardNode();
    if (selected && typeof selected.getAttribute === 'function'
      && selected.getAttribute('data-game-id') === source.gameId) {
      return selected;
    }
    return gameCardNodes().find(node => (
      typeof node.getAttribute === 'function' && node.getAttribute('data-game-id') === source.gameId
    )) || null;
  }

  function closeGameActionsMenu(options) {
    const restore = Boolean(options && options.restoreFocus);
    const origin = {
      gameId: gameActionsMenu.gameId,
      pane: gameActionsMenu.pane,
      home: gameActionsMenu.home,
    };
    const menu = nodes.gameActions || (typeof document.getElementById === 'function'
      ? document.getElementById('game-actions-menu')
      : null);
    if (menu) {
      menu.hidden = true;
      if (typeof menu.replaceChildren === 'function') menu.replaceChildren();
    }
    gameActionsMenu = { open: false, gameId: '', pane: origin.pane || catalogPane(), home: null };
    if (!restore || !origin.gameId) return;
    if (origin.home) homeFocus = { rail: origin.home.rail, card: origin.home.card };
    keyboardPane = origin.pane === 'home' || origin.pane === 'grid' ? origin.pane : catalogPane();
    const card = originatingGameCard(origin);
    if (card) focusWithoutScroll(card);
    writePaneAttribute();
  }

  function viewportSize() {
    const view = typeof window !== 'undefined' ? window : root;
    const width = Number(view && view.innerWidth);
    const height = Number(view && view.innerHeight);
    return {
      width: Number.isFinite(width) && width > 0 ? width : 0,
      height: Number.isFinite(height) && height > 0 ? height : 0,
    };
  }

  function measuredBox(node) {
    if (node && typeof node.getBoundingClientRect === 'function') {
      try {
        const rect = node.getBoundingClientRect();
        return {
          width: Number(rect.width) || 0,
          height: Number(rect.height) || 0,
        };
      } catch (_) {
        /* fall through */
      }
    }
    return {
      width: Number(node && node.offsetWidth) || 0,
      height: Number(node && node.offsetHeight) || 0,
    };
  }

  function clampGameActionsMenu(menu) {
    if (!menu || !menu.style) return;
    const view = viewportSize();
    const box = measuredBox(menu);
    if (!view.width || !view.height || !box.width || !box.height) return;
    const margin = 8;
    let left = Number.parseFloat(menu.style.left);
    let top = Number.parseFloat(menu.style.top);
    if (!Number.isFinite(left)) left = margin;
    if (!Number.isFinite(top)) top = margin;
    const maxLeft = Math.max(margin, view.width - box.width - margin);
    const maxTop = Math.max(margin, view.height - box.height - margin);
    menu.style.left = `${Math.min(Math.max(margin, left), maxLeft)}px`;
    menu.style.top = `${Math.min(Math.max(margin, top), maxTop)}px`;
  }

  function positionGameActionsMenu(menu, card, event) {
    let left = event && Number.isFinite(event.clientX) ? event.clientX : NaN;
    let top = event && Number.isFinite(event.clientY) ? event.clientY : NaN;
    if ((!Number.isFinite(left) || !Number.isFinite(top))
      && card && typeof card.getBoundingClientRect === 'function') {
      try {
        const rect = card.getBoundingClientRect();
        left = Number(rect.left) || 0;
        top = Number(rect.bottom) || 0;
      } catch (_) {
        left = 0;
        top = 0;
      }
    }
    if (!Number.isFinite(left)) left = 0;
    if (!Number.isFinite(top)) top = 0;
    if (!menu.style) menu.style = {};
    menu.style.position = 'fixed';
    menu.style.left = `${left}px`;
    menu.style.top = `${top}px`;
    clampGameActionsMenu(menu);
  }

  function populateGameActionsMenu(menu, game) {
    menu.replaceChildren();
    const play = launchControl(game);
    const playItem = element('button', 'game-actions-item', play.label);
    playItem.type = 'button';
    playItem.id = 'game-action-play';
    playItem.setAttribute('role', 'menuitem');
    playItem.disabled = !play.enabled;
    if (play.reason) playItem.setAttribute('aria-label', `${play.label}. ${play.reason}`);
    playItem.addEventListener('click', async () => {
      closeGameActionsMenu({ restoreFocus: true });
      if (!state.selectedLiveGame || state.selectedLiveGame.id !== game.id) {
        await selectGame(game.id);
      }
      return launchSelected();
    });
    menu.appendChild(playItem);
    const favorite = element('button', 'game-actions-item', game.favorite === true ? 'Unfavorite' : 'Favorite');
    favorite.type = 'button';
    favorite.id = 'game-action-favorite';
    favorite.setAttribute('role', 'menuitem');
    favorite.addEventListener('click', () => {
      closeGameActionsMenu({ restoreFocus: true });
      return controller.toggleFavorite(game.id);
    });
    menu.appendChild(favorite);
    (state.collections || []).forEach(collection => {
      if (!collection || !collection.id) return;
      const member = Array.isArray(game.collections) && game.collections.includes(collection.id);
      const item = element('button', 'game-actions-item', member
        ? `Remove from ${collection.name}`
        : `Add to ${collection.name}`);
      item.type = 'button';
      item.id = `game-action-collection-${collection.id}`;
      item.setAttribute('role', 'menuitem');
      item.setAttribute('data-collection', collection.id);
      item.addEventListener('click', () => {
        closeGameActionsMenu({ restoreFocus: true });
        return controller.toggleCollectionMember(collection.id, game.id);
      });
      menu.appendChild(item);
    });
  }

  function openGameActionsMenu(card, event) {
    if (attractActive || settingsIsOpen()) return false;
    const target = closestGameCard(card) || card;
    const game = gameFromCard(target);
    if (!game || !target) return false;
    const menu = gameActionsMenuNode();
    const pane = paneForGameCard(target);
    const home = homeCoordForCard(target);
    if (home) homeFocus = { rail: home.rail, card: home.card };
    if (pane === 'home' || pane === 'grid') keyboardPane = pane;
    gameActionsMenu = { open: false, gameId: game.id, pane, home };
    const alreadySelected = Boolean(state.selectedLiveGame && state.selectedLiveGame.id === game.id);
    if (!alreadySelected) {
      void selectGame(game.id);
    } else if (home) {
      renderCatalog();
    }
    gameActionsMenu.open = true;
    populateGameActionsMenu(menu, game);
    positionGameActionsMenu(menu, originatingGameCard() || target, event);
    menu.hidden = false;
    clampGameActionsMenu(menu);
    writePaneAttribute();
    const first = gameActionsMenuItems()[0];
    if (first) focusGameActionsItem(first);
    return true;
  }

  function revealGameActionsItem(item) {
    if (!item) return;
    const menu = gameActionsMenuNode();
    const viewHeight = Number(menu && menu.clientHeight);
    const top = Number(item.offsetTop);
    if (menu && viewHeight > 0 && Number.isFinite(top)) {
      const height = Number(item.offsetHeight) || 0;
      const viewTop = Number(menu.scrollTop) || 0;
      if (top < viewTop) {
        menu.scrollTop = Math.max(0, top);
        return;
      }
      if (top + height > viewTop + viewHeight) {
        menu.scrollTop = Math.max(0, top + height - viewHeight);
      }
      return;
    }
    if (typeof item.scrollIntoView !== 'function') return;
    try {
      item.scrollIntoView({ block: 'nearest', inline: 'nearest' });
    } catch (_) {
      try { item.scrollIntoView(); } catch (__) { /* ignore */ }
    }
  }

  function focusGameActionsItem(item) {
    if (!item) return;
    focusWithoutScroll(item);
    revealGameActionsItem(item);
  }

  function moveGameActionsMenu(delta, edge) {
    const items = gameActionsMenuItems();
    if (!items.length) return;
    if (edge === 'start') {
      focusGameActionsItem(items[0]);
      return;
    }
    if (edge === 'end') {
      focusGameActionsItem(items[items.length - 1]);
      return;
    }
    const active = typeof document !== 'undefined' ? document.activeElement : null;
    const current = items.indexOf(active);
    const next = current < 0 ? 0 : Math.max(0, Math.min(items.length - 1, current + delta));
    focusGameActionsItem(items[next]);
  }

  function isGameActionsMenuOpenKey(event) {
    if (!event) return false;
    if (event.key === 'ContextMenu') return true;
    return event.key === 'F10' && event.shiftKey === true;
  }

  function openGameActionsMenuFromEvent(event) {
    const fromTarget = closestGameCard(event && event.target);
    if (fromTarget) return openGameActionsMenu(fromTarget, event);
    if (keyboardPane !== 'grid' && keyboardPane !== 'home') return false;
    const selected = selectedCardNode();
    return selected ? openGameActionsMenu(selected, event) : false;
  }


  function setHealth(text, className) {
    nodes.health.textContent = text;
    nodes.health.className = className;
  }

  function retryButton(label, action) {
    const button = element('button', 'button secondary', label);
    button.type = 'button';
    button.addEventListener('click', action);
    return button;
  }

  function updateLaunchStatus() {
    const presentation = launchStatus(state.launchState, state.launchMessage);
    nodes.launchStatus.textContent = presentation.text;
    nodes.launchStatus.setAttribute('role', presentation.role);
  }

  let refreshSessionButton;
  let stopSessionButton;
  let attachInputButton;
  let detachInputButton;
  let captureKeyboardButton;
  let captureMouseButton;
  let capturedMouseButtons = 0;
  let sessionActionReason;
  // Keyboard capture forwards every physical key, including Escape and
  // Backspace, to a fes.keyboard.hid session. Stop stays on the Stop button.
  const keyboardCapture = { active: false, held: new Set() };

  function releaseCapturedMouse() {
    capturedMouseButtons = 0;
    void controller.sendMouseRelative(0,0,0);
    if (document.pointerLockElement === nodes.sessionPanel) document.exitPointerLock?.();
  }
  function mouseCaptured() { return controller.mouseAllowed() && document.pointerLockElement === nodes.sessionPanel; }

  function releaseCapturedKeys() {
    for (const usage of keyboardCapture.held) void controller.sendKeyboardHID(usage, false);
    keyboardCapture.held.clear();
    void controller.flushKeyboardHID();
  }

  function stopKeyboardCapture() {
    if (!keyboardCapture.active && keyboardCapture.held.size === 0) return;
    releaseCapturedKeys();
    keyboardCapture.active = false;
  }

  function toggleKeyboardCapture() {
    if (keyboardCapture.active) {
      stopKeyboardCapture();
    } else if (controller.keyboardHIDAllowed()) {
      keyboardCapture.active = true;
    }
    renderSession();
  }

  function forwardCapturedKey(event, down) {
    event.preventDefault?.();
    event.stopPropagation?.();
    const usage = hidUsageForCode(event.code);
    if (!usage) return;
    if (down) {
      if (event.repeat || keyboardCapture.held.has(usage)) return;
      keyboardCapture.held.add(usage);
    } else {
      if (!keyboardCapture.held.has(usage)) return;
      keyboardCapture.held.delete(usage);
    }
    void controller.sendKeyboardHID(usage, down);
  }

  function sessionStatusText() {
    if (state.activeMutation === 'launch') return 'Launching session…';
    if (state.activeMutation === 'stop') return 'Stopping session…';
    if (state.activeMutation === 'attach') return 'Attaching input…';
    if (state.activeMutation === 'detach') return 'Detaching input…';
    switch (state.sessionPhase) {
      case 'loading': return 'Checking session status…';
      case 'active': return 'Active session';
      case 'stopping': return 'Stopping session…';
      case 'stopped': return 'Session stopped.';
      case 'unavailable': return 'Session status unavailable. Retry to check the local host.';
      case 'malformed': return 'The local host returned an invalid session response. Retry.';
      case 'error': return state.session && state.session.state === 'failed'
        ? 'The local host reports a failed session.'
        : 'The session operation could not be confirmed.';
      default: return 'No active session.';
    }
  }

  function sessionFact(label, value) {
    const fact = element('div', 'session-detail');
    fact.appendChild(element('strong', '', label));
    fact.appendChild(element('span', 'session-id', value));
    return fact;
  }

  function renderSessionDetails() {
    nodes.sessionDetails.replaceChildren();
    const session = state.session;
    if (!session) {
      nodes.sessionDetails.appendChild(sessionFact('State', state.sessionPhase === 'loading' ? 'checking' : state.sessionPhase));
      return;
    }
    nodes.sessionDetails.appendChild(sessionFact('State', session.state));
    if (state.sessionAuthority !== 'authoritative') {
      const authorityText = state.sessionAuthority === 'last-known'
        ? state.sessionPhase === 'malformed'
          ? 'Last-known session details; current status response was malformed.'
          : 'Last-known session details; current status is unavailable.'
        : 'Last-known session details; current status is still being checked.';
      nodes.sessionDetails.appendChild(sessionFact('Authority', authorityText));
    }
    if (session.state !== 'active') return;
    if (session.game_id !== undefined) {
      nodes.sessionDetails.appendChild(sessionFact('Game ID', session.game_id));
      nodes.sessionDetails.appendChild(sessionFact(
        'Title',
        state.sessionGameTitle || 'Title unavailable in the current live catalog.',
      ));
    }
    if (session.system !== undefined) nodes.sessionDetails.appendChild(sessionFact('System', session.system));
    if (session.execution !== undefined) nodes.sessionDetails.appendChild(sessionFact('Execution', session.execution));
	if (session.media !== undefined) {
      nodes.sessionDetails.appendChild(sessionFact('Media', session.media));
    }
    if (session.progress) {
      nodes.sessionDetails.appendChild(sessionFact('Progress stage', boundedMessage(session.progress.stage, '—', 120)));
      nodes.sessionDetails.appendChild(sessionFact('Progress message', boundedMessage(session.progress.message, '—', 240)));
    }
    if (session.input) {
      nodes.sessionDetails.appendChild(sessionFact('Input state', session.input.state));
      nodes.sessionDetails.appendChild(sessionFact('Input readiness', session.input.ready ? 'Ready' : 'Not ready'));
    }
    if (session.keyboard_hid) {
      nodes.sessionDetails.appendChild(sessionFact('Keyboard', keyboardCapture.active
        ? 'Captured: every key, including Escape and Backspace, goes to the machine. Use Stop session to end play.'
        : 'Capture the keyboard to type on the machine.'));
    }
  }

  function renderSessionPreview() {
    const visible = Boolean(
      state.sessionAuthority === 'authoritative'
      && state.session
      && state.session.state === 'active'
      && state.session.execution === 'fpga_native'
      && state.session.media === 'active',
    );
    nodes.sessionPreview.hidden = !visible;
    if (visible) {
      if (nodes.sessionPreviewImage.getAttribute('src') !== '/api/v1/session/preview') {
        nodes.sessionPreviewImage.setAttribute('src', '/api/v1/session/preview');
      }
    } else {
      nodes.sessionPreviewImage.removeAttribute('src');
    }
  }

  function ensureSessionActions() {
    if (!refreshSessionButton) {
      refreshSessionButton = element('button', 'button secondary', 'Refresh session');
      refreshSessionButton.id = 'refresh-session';
      refreshSessionButton.type = 'button';
      refreshSessionButton.addEventListener('click', loadSession);
      nodes.sessionActions.appendChild(refreshSessionButton);
    }
    if (!stopSessionButton) {
      stopSessionButton = element('button', 'button', 'Stop session');
      stopSessionButton.id = 'stop-session';
      stopSessionButton.type = 'button';
      stopSessionButton.addEventListener('click', stopSession);
      nodes.sessionActions.appendChild(stopSessionButton);
    }
    if (!attachInputButton) {
      attachInputButton = element('button', 'button secondary', 'Attach input');
      attachInputButton.id = 'attach-session-input';
      attachInputButton.type = 'button';
      attachInputButton.addEventListener('click', attachInput);
      nodes.sessionActions.appendChild(attachInputButton);
    }
    if (!detachInputButton) {
      detachInputButton = element('button', 'button secondary', 'Detach input');
      detachInputButton.id = 'detach-session-input';
      detachInputButton.type = 'button';
      detachInputButton.addEventListener('click', detachInput);
      nodes.sessionActions.appendChild(detachInputButton);
    }
    if (!captureKeyboardButton) {
      captureKeyboardButton = element('button', 'button secondary', 'Capture keyboard');
      captureKeyboardButton.id = 'capture-session-keyboard';
      captureKeyboardButton.type = 'button';
      captureKeyboardButton.addEventListener('click', toggleKeyboardCapture);
      nodes.sessionActions.appendChild(captureKeyboardButton);
    }
    if (!captureMouseButton) {
      captureMouseButton = element('button','button secondary','Capture mouse');
      captureMouseButton.id = 'capture-session-mouse';
      captureMouseButton.type = 'button';
      captureMouseButton.addEventListener('click', () => {
        if (mouseCaptured()) releaseCapturedMouse();
        else if (controller.mouseAllowed()) {
          try { Promise.resolve(nodes.sessionPanel.requestPointerLock?.()).catch(() => {}); } catch (_) {}
        }
      });
      nodes.sessionActions.appendChild(captureMouseButton);
    }
    if (!sessionActionReason) {
      sessionActionReason = element('p', 'launch-reason');
      sessionActionReason.id = 'session-action-reason';
      nodes.sessionActions.appendChild(sessionActionReason);
    }
  }

  function sessionNeedsAttention() {
    if (state.activeMutation) return true;
    if (state.sessionMessage) return true;
    if (state.launchState === 'launching' || state.launchState === 'launch_error') return true;
    if (state.session && state.session.state === 'active') return true;
    return ['active', 'stopping', 'error', 'unavailable', 'malformed'].includes(state.sessionPhase);
  }

  function renderSession() {
    ensureSessionActions();
    const canCapture = controller.keyboardHIDAllowed();
    if (!canCapture) stopKeyboardCapture();
    const busy = Boolean(state.activeMutation) || state.sessionPhase === 'loading';
    nodes.sessionPanel.setAttribute('aria-busy', String(busy));
    nodes.sessionPanel.className = sessionNeedsAttention() ? 'session-panel' : 'session-panel session-quiet';
    nodes.sessionStatus.textContent = sessionStatusText();
    nodes.sessionMessage.textContent = state.sessionMessage || '';
    renderSessionPreview();
    renderSessionDetails();
    const conflictReason = state.activeMutation ? 'A session transition is already in progress.' : '';
    const hasActiveSession = Boolean(
      state.sessionAuthority === 'authoritative'
      && state.session
      && state.session.state === 'active',
    );
    const stopReason = conflictReason || (hasActiveSession
      ? ''
      : state.sessionAuthority === 'last-known'
        ? 'Current session status is not authoritative; retry before stopping.'
        : 'No current authoritative active session is available to stop.');
    const fpgaNative = hasActiveSession && state.session.execution === 'fpga_native';
    const inputState = hasActiveSession && state.session.input ? state.session.input.state : '';
    const inputBusy = fpgaNative && (inputState === 'starting' || inputState === 'reconnecting');
    const canDetach = fpgaNative && inputState === 'attached';
    const canAttach = fpgaNative && Boolean(inputState) && inputState !== 'attached' && !inputBusy;
    const inputReason = conflictReason || (fpgaNative
      ? (inputBusy
        ? 'Input is still transitioning; wait before attach or detach.'
        : (!state.session.input
          ? ''
          : (canDetach || canAttach ? '' : 'Input is not in a state that can be changed.')))
      : '');
    refreshSessionButton.disabled = Boolean(state.activeMutation);
    stopSessionButton.disabled = Boolean(stopReason);
    stopSessionButton.hidden = !hasActiveSession && !state.activeMutation;
    attachInputButton.hidden = !canAttach && state.activeMutation !== 'attach';
    attachInputButton.disabled = Boolean(conflictReason) || !canAttach;
    detachInputButton.hidden = !canDetach && state.activeMutation !== 'detach';
    detachInputButton.disabled = Boolean(conflictReason) || !canDetach;
    captureMouseButton.hidden = !controller.mouseAllowed();
    captureMouseButton.textContent = mouseCaptured() ? 'Release mouse' : 'Capture mouse';
    captureMouseButton.setAttribute('aria-pressed',String(mouseCaptured()));
    if (!controller.mouseAllowed() && capturedMouseButtons) releaseCapturedMouse();
    captureKeyboardButton.hidden = !canCapture;
    captureKeyboardButton.textContent = keyboardCapture.active ? 'Release keyboard' : 'Capture keyboard';
    captureKeyboardButton.setAttribute('aria-pressed', String(keyboardCapture.active));
    sessionActionReason.textContent = conflictReason || (!hasActiveSession ? stopReason : inputReason);
    const stopRefreshDescribed = Boolean(conflictReason) || Boolean(!hasActiveSession && stopReason);
    const inputDescribed = Boolean(conflictReason) || Boolean(hasActiveSession && inputReason);
    if (stopRefreshDescribed) {
      refreshSessionButton.setAttribute('aria-describedby', 'session-action-reason');
      stopSessionButton.setAttribute('aria-describedby', 'session-action-reason');
    } else {
      refreshSessionButton.removeAttribute?.('aria-describedby');
      stopSessionButton.removeAttribute?.('aria-describedby');
    }
    if (inputDescribed) {
      attachInputButton.setAttribute('aria-describedby', 'session-action-reason');
      detachInputButton.setAttribute('aria-describedby', 'session-action-reason');
    } else {
      attachInputButton.removeAttribute?.('aria-describedby');
      detachInputButton.removeAttribute?.('aria-describedby');
    }
  }

  function isHomeView() {
    return state.libraryView === 'home';
  }

  function isListLayout() {
    return !isHomeView() && state.catalogLayout === 'list';
  }

  function catalogPane() {
    return isHomeView() ? 'home' : 'grid';
  }

  function catalogColumns() {
    return isListLayout() ? 1 : wallColumns();
  }

  function syncCatalogLayoutControls() {
    const home = isHomeView();
    const list = state.catalogLayout === 'list';
    if (nodes.layoutGroup) nodes.layoutGroup.hidden = home;
    if (nodes.layoutCover) nodes.layoutCover.setAttribute('aria-pressed', String(!list));
    if (nodes.layoutList) nodes.layoutList.setAttribute('aria-pressed', String(list));
  }

  function navSelected(kind, platform) {
    if (kind === 'home') return isHomeView();
    if (isHomeView()) return false;
    if (kind === 'favorites') return state.collection === 'favorites' && !state.platformQuery;
    if (kind === 'recents') return state.collection === 'recents' && !state.platformQuery;
    if (kind === 'continue') return state.collection === 'continue' && !state.platformQuery;
    if (kind === 'unplayed') return state.collection === 'unplayed' && !state.platformQuery;
    if (kind === 'recently_added') return state.collection === 'recently_added' && !state.platformQuery;
    if (kind === 'collection') return Boolean(platform) && state.collection === platform && !state.platformQuery;
    if (kind === 'platform') return Boolean(platform) && state.platformQuery === platform;
    return !state.collection && !state.platformQuery;
  }

  function setRovingTab(node, selected) {
    if (!node) return;
    node.tabIndex = selected ? 0 : -1;
  }

  function renderLibraryNav() {
    if (nodes.navHome) nodes.navHome.className = 'nav-item' + (navSelected('home') ? ' selected' : '');
    if (nodes.navAll) nodes.navAll.className = 'nav-item' + (navSelected('all') ? ' selected' : '');
    if (nodes.navContinue) nodes.navContinue.className = 'nav-item' + (navSelected('continue') ? ' selected' : '');
    if (nodes.navFavorites) nodes.navFavorites.className = 'nav-item' + (navSelected('favorites') ? ' selected' : '');
    if (nodes.navRecents) nodes.navRecents.className = 'nav-item' + (navSelected('recents') ? ' selected' : '');
    if (nodes.navUnplayed) nodes.navUnplayed.className = 'nav-item' + (navSelected('unplayed') ? ' selected' : '');
    if (nodes.navRecentlyAdded) nodes.navRecentlyAdded.className = 'nav-item' + (navSelected('recently_added') ? ' selected' : '');
    setRovingTab(nodes.navHome, navSelected('home'));
    setRovingTab(nodes.navAll, navSelected('all'));
    setRovingTab(nodes.navContinue, navSelected('continue'));
    setRovingTab(nodes.navFavorites, navSelected('favorites'));
    setRovingTab(nodes.navRecents, navSelected('recents'));
    setRovingTab(nodes.navUnplayed, navSelected('unplayed'));
    setRovingTab(nodes.navRecentlyAdded, navSelected('recently_added'));
    if (nodes.collectionList) {
      nodes.collectionList.replaceChildren();
      (state.collections || []).forEach(collection => {
        const selected = navSelected('collection', collection.id);
        const button = element('button', 'nav-item' + (selected ? ' selected' : ''));
        button.type = 'button';
        button.id = `nav-collection-${collection.id}`;
        button.setAttribute('data-collection', collection.id);
        setRovingTab(button, selected);
        button.appendChild(element('span', '', collection.name || collection.id));
        button.addEventListener('click', () => {
          keyboardPane = 'rail';
          navigateLibrary(() => controller.setLibraryNav(collection.id, ''), true);
        });
        nodes.collectionList.appendChild(button);
      });
    }
    const customSelected = (state.collections || []).some(item => navSelected('collection', item.id));
    const editing = collectionEditor !== null;
    if (nodes.createCollection) nodes.createCollection.hidden = editing;
    if (nodes.collectionNameLabel) nodes.collectionNameLabel.hidden = !editing;
    if (nodes.saveCollection) nodes.saveCollection.hidden = !editing;
    if (nodes.renameCollection) nodes.renameCollection.hidden = !customSelected || editing;
    if (nodes.deleteCollection) nodes.deleteCollection.hidden = !customSelected || editing;
    if (!nodes.platformList) return;
    nodes.platformList.replaceChildren();
    (state.platforms || []).forEach(platform => {
      const selected = navSelected('platform', platform.id);
      const button = element('button', 'nav-item' + (selected ? ' selected' : ''));
      button.type = 'button';
      button.setAttribute('data-platform', platform.id);
      setRovingTab(button, selected);
      button.appendChild(element('span', '', platform.label || systemLabel(platform.id)));
      button.appendChild(element('span', 'platform-count', String(platform.game_count || 0)));
      button.addEventListener('click', () => {
        keyboardPane = 'rail';
        navigateLibrary(() => controller.setLibraryNav('', platform.id), true);
      });
      nodes.platformList.appendChild(button);
    });
  }

  function beginCollectionEditor(mode) {
    const selected = (state.collections || []).find(item => item.id === state.collection);
    collectionEditor = {
      mode,
      collectionID: mode === 'rename' && selected ? selected.id : '',
      busy: false,
    };
    if (nodes.collectionName) {
      nodes.collectionName.value = mode === 'rename' && selected ? selected.name : '';
    }
    if (nodes.saveCollection) nodes.saveCollection.disabled = false;
    renderLibraryNav();
    if (nodes.collectionName) focusWithoutScroll(nodes.collectionName);
  }

  function cancelCollectionEditor() {
    collectionEditor = null;
    if (nodes.collectionName) nodes.collectionName.value = '';
    if (nodes.saveCollection) nodes.saveCollection.disabled = false;
    renderLibraryNav();
  }

  async function saveCollectionEditor() {
    const editor = collectionEditor;
    if (!editor || editor.busy) return;
    const name = nodes.collectionName ? nodes.collectionName.value : '';
    editor.busy = true;
    if (nodes.saveCollection) nodes.saveCollection.disabled = true;
    try {
      if (editor.mode === 'rename') {
        if (!editor.collectionID) return;
        await controller.renameCollection(editor.collectionID, name);
      } else {
        await controller.createCollection(name);
      }
      if (collectionEditor !== editor) return;
      collectionEditor = null;
      if (nodes.collectionName) nodes.collectionName.value = '';
    } catch (_) {
      /* keep the same editor so retry stays on the original create/rename */
    } finally {
      if (collectionEditor === editor) {
        editor.busy = false;
        if (nodes.saveCollection) nodes.saveCollection.disabled = false;
      }
      renderLibraryNav();
    }
  }

  let wallObserver = null;
  let wallStartObserver = null;
  let wallStart = 0;
  let cardMarksObservers = [];

  function readStylePx(styles, names, fallback) {
    if (!styles) return fallback;
    const keys = Array.isArray(names) ? names : [names];
    for (const name of keys) {
      const raw = (String(name).startsWith('--') || String(name).includes('-'))
        && typeof styles.getPropertyValue === 'function'
        ? styles.getPropertyValue(name)
        : styles[name];
      const value = parseFloat(raw);
      if (Number.isFinite(value)) return value;
    }
    return fallback;
  }

  function wallMetrics() {
    const list = nodes.list;
    const width = Number(list && list.clientWidth) || 210;
    const styles = typeof root.getComputedStyle === 'function' && list
      ? root.getComputedStyle(list)
      : null;
    const padding = readStylePx(styles, ['padding-left', 'paddingLeft'], 0)
      + readStylePx(styles, ['padding-right', 'paddingRight'], 0);
    const gap = readStylePx(styles, ['column-gap', 'columnGap', 'gap'], 14);
    const minTrack = readStylePx(styles, ['--wall-min-track'], 210);
    const available = Math.max(1, width - padding);
    const trackMin = Math.min(minTrack, available);
    const cols = Math.max(1, Math.floor((available + gap) / (trackMin + gap)));
    const cardWidth = Math.max(1, (available - gap * Math.max(0, cols - 1)) / cols);
    return { cols, cardWidth, gap };
  }

  function wallColumns() {
    return wallMetrics().cols;
  }

  function listRowStride() {
    const list = nodes.list;
    const styles = typeof root.getComputedStyle === 'function' && list
      ? root.getComputedStyle(list)
      : null;
    return Math.max(1, readStylePx(styles, ['--list-row-stride'], 78));
  }

  function disconnectCardMarksObservers() {
    cardMarksObservers.forEach(observer => {
      if (observer && typeof observer.disconnect === 'function') observer.disconnect();
    });
    cardMarksObservers = [];
  }

  function disconnectWallObservers() {
    if (wallObserver) {
      wallObserver.disconnect();
      wallObserver = null;
    }
    if (wallStartObserver) {
      wallStartObserver.disconnect();
      wallStartObserver = null;
    }
    disconnectCardMarksObservers();
  }

  function appendWallSpacer(count, edge) {
    if (count <= 0) return null;
    const spacer = element('div', 'wall-spacer');
    spacer.setAttribute('data-wall-spacer', edge);
    if (isListLayout()) {
      spacer.style.height = `${count * listRowStride()}px`;
    } else {
      const metrics = wallMetrics();
      const rows = Math.ceil(count / metrics.cols);
      spacer.style.height = `${rows * Math.round(metrics.cardWidth * 1.5 + metrics.gap)}px`;
    }
    nodes.list.appendChild(spacer);
    return spacer;
  }

  function observeWallSentinel(sentinel, loadedCount) {
    const Observer = root.IntersectionObserver;
    if (typeof Observer !== 'function') return;
    if (wallObserver) wallObserver.disconnect();
    wallObserver = new Observer(entries => {
      if (!entries.some(entry => entry.isIntersecting)) return;
      if (state.nextCursor) {
        controller.loadMoreCatalog();
        return;
      }
      if (loadedCount > wallStart + WALL_WINDOW) {
        wallStart = Math.min(loadedCount - WALL_WINDOW, wallStart + Math.floor(WALL_WINDOW / 2));
        renderCatalog();
      }
    }, { root: null, rootMargin: '240px', threshold: 0.01 });
    wallObserver.observe(sentinel);
  }

  function observeWallShift(sentinel, delta) {
    const Observer = root.IntersectionObserver;
    if (typeof Observer !== 'function') return;
    if (wallStartObserver) wallStartObserver.disconnect();
    wallStartObserver = new Observer(entries => {
      if (!entries.some(entry => entry.isIntersecting)) return;
      const next = Math.max(0, wallStart + delta);
      if (next === wallStart) return;
      wallStart = next;
      renderCatalog();
    }, { root: null, rootMargin: '80px', threshold: 0.01 });
    wallStartObserver.observe(sentinel);
  }

  function renderHomeRails() {
    const view = catalogViewState(state);
    nodes.catalog.setAttribute('aria-busy', view === 'loading' ? 'true' : 'false');
    syncCatalogLayoutControls();
    if (nodes.list) nodes.list.className = 'home-rails';
    disconnectCardMarksObservers();
    nodes.list.replaceChildren();
    nodes.actions.replaceChildren();
    nodes.status.textContent = view;
    wallStart = 0;
    disconnectWallObservers();
    syncCatalogFilters();
    if (view === 'loading') {
      nodes.list.appendChild(element('p', 'status-message', 'Loading games…'));
      return;
    }
    if (view === 'catalog_error') {
      nodes.list.appendChild(element('p', 'status-message error', 'The catalog could not be loaded.'));
      nodes.actions.appendChild(retryButton('Retry catalog', loadCatalog));
      return;
    }
    if (view === 'empty' || view === 'no_matches') {
      nodes.list.appendChild(element('p', 'status-message', 'Home has no Continue, Favorites, Recent, or collection titles yet.'));
      nodes.actions.appendChild(retryButton('Reload catalog', loadCatalog));
      return;
    }
    nodes.status.textContent = state.metadataFallbackCount ? 'populated metadata_fallback' : 'populated';
    const rails = state.homeRails || [];
    if (nodes.count) {
      const total = rails.reduce((sum, rail) => sum + ((rail.gameViews && rail.gameViews.length) || 0), 0);
      nodes.count.textContent = formatCatalogCount(total, total);
    }
    rails.forEach((rail, railIndex) => {
      const section = element('section', 'home-rail');
      section.setAttribute('data-home-rail', rail.id);
      const header = element('div', 'home-rail-header');
      header.appendChild(element('h2', 'home-rail-title', rail.name));
      const seeAll = element('button', 'home-rail-see-all', 'See all');
      seeAll.type = 'button';
      seeAll.setAttribute('data-see-all', rail.id);
      seeAll.addEventListener('click', () => {
        keyboardPane = 'rail';
        return navigateLibrary(() => controller.setLibraryNav(rail.id, ''), true);
      });
      header.appendChild(seeAll);
      section.appendChild(header);
      const track = element('div', 'home-rail-track');
      track.setAttribute('data-home-track', rail.id);
      (rail.gameViews || []).forEach((item, cardIndex) => {
        renderCard(item, item.live, track, 'home', { rail: railIndex, card: cardIndex });
      });
      section.appendChild(track);
      nodes.list.appendChild(section);
    });
  }

  function renderCatalog() {
    if (isHomeView()) {
      renderHomeRails();
      return;
    }
    const view = catalogViewState(state);
    nodes.catalog.setAttribute('aria-busy', view === 'loading' ? 'true' : 'false');
    syncCatalogLayoutControls();
    if (nodes.list) nodes.list.className = isListLayout() ? 'game-list' : 'game-grid';
    disconnectCardMarksObservers();
    nodes.list.replaceChildren();
    nodes.actions.replaceChildren();
    nodes.status.textContent = view;
    syncCatalogFilters();
    if (view === 'loading') {
      wallStart = 0;
      disconnectWallObservers();
      nodes.list.appendChild(element('p', 'status-message', 'Loading games…'));
      return;
    }
    if (view === 'catalog_error') {
      nodes.list.appendChild(element('p', 'status-message error', 'The catalog could not be loaded.'));
      nodes.actions.appendChild(retryButton('Retry catalog', loadCatalog));
      return;
    }
    if (view === 'empty' || view === 'no_matches') {
      nodes.list.appendChild(element('p', 'status-message', state.query ? 'No matching games.' : (state.collection ? 'This collection is empty.' : 'The library is empty. Catalog scan is an internal CLI command; this page only reads the current catalog.')));
      nodes.actions.appendChild(retryButton('Reload catalog', loadCatalog));
      return;
    }
    nodes.status.textContent = state.metadataFallbackCount ? 'populated metadata_fallback' : 'populated';
    const visible = state.gameViews;
    if (visible.length === 0 && state.nextCursor) {
      nodes.list.appendChild(element('p', 'status-message', 'Looking for matching games…'));
      const sentinel = element('div', 'wall-sentinel');
      sentinel.setAttribute('data-wall-sentinel', 'true');
      nodes.list.appendChild(sentinel);
      observeWallSentinel(sentinel, 0);
      if (typeof root.IntersectionObserver !== 'function') {
        controller.loadMoreCatalog();
      }
      return;
    }
    if (nodes.count) {
      const extra = state.nextCursor ? '+' : '';
      nodes.count.textContent = extra
        ? `${formatCatalogCount(visible.length, state.games.length)} and more`
        : formatCatalogCount(visible.length, state.games.length);
    }
    const selectedIndex = visible.findIndex(item => isSelectedGame(state.selectedLiveGame, item.live));
    if (visible.length <= WALL_WINDOW) {
      wallStart = 0;
    } else if (selectedIndex >= 0 && (selectedIndex < wallStart || selectedIndex >= wallStart + WALL_WINDOW)) {
      wallStart = Math.max(0, Math.min(selectedIndex - Math.floor(WALL_WINDOW / 2), visible.length - WALL_WINDOW));
    } else {
      wallStart = Math.max(0, Math.min(wallStart, visible.length - WALL_WINDOW));
    }
    const remaining = Math.max(0, visible.length - wallStart - WALL_WINDOW);
    if (wallStart > 0) {
      const startSentinel = appendWallSpacer(wallStart, 'start');
      if (startSentinel) observeWallShift(startSentinel, -Math.floor(WALL_WINDOW / 2));
    }
    visible.slice(wallStart, wallStart + WALL_WINDOW).forEach(item => renderCard(item, item.live));
    if (remaining > 0 || state.nextCursor) {
      const sentinel = appendWallSpacer(remaining, 'end') || element('div', 'wall-sentinel');
      if (!sentinel.parentNode) {
        sentinel.setAttribute('data-wall-sentinel', 'true');
        nodes.list.appendChild(sentinel);
      } else {
        sentinel.setAttribute('data-wall-sentinel', 'true');
      }
      observeWallSentinel(sentinel, visible.length);
    }
  }

  function catalogSortRecentsOption() {
    const select = nodes.sortFilter;
    if (!select) return null;
    const kids = select.options || select.children || [];
    for (let index = 0; index < kids.length; index += 1) {
      if (kids[index] && kids[index].value === 'recents') return kids[index];
    }
    return null;
  }

  function syncCatalogSortRecentsOption(show) {
    const option = catalogSortRecentsOption();
    if (!option) return;
    option.hidden = !show;
    option.disabled = !show;
  }

  function syncCatalogSortControl() {
    if (!nodes.sortFilter) return;
    const hidden = catalogSortControlHidden(state);
    const overridden = catalogSortOverridden(state);
    const effective = catalogEffectiveSort(state);
    syncCatalogSortRecentsOption(effective === 'recents');
    nodes.sortFilter.value = effective;
    nodes.sortFilter.disabled = overridden;
    nodes.sortFilter.hidden = hidden;
    if (nodes.sortFilterLabel) nodes.sortFilterLabel.hidden = hidden;
    if (nodes.sortFilterWrap) nodes.sortFilterWrap.hidden = hidden;
    if (overridden) {
      nodes.sortFilter.setAttribute('data-sort-override', effective);
      nodes.sortFilter.setAttribute(
        'title',
        effective === 'recently_added'
          ? 'This view uses recently added order. Year and Platform apply to All games.'
          : effective === 'recents'
            ? 'This view uses recent play order. Year and Platform apply to All games.'
            : 'This view uses title order. Year and Platform apply to All games.',
      );
      nodes.sortFilter.setAttribute('aria-label', catalogSortOverrideLabel(effective));
    } else {
      nodes.sortFilter.removeAttribute('data-sort-override');
      nodes.sortFilter.removeAttribute('title');
      nodes.sortFilter.setAttribute('aria-label', 'Sort');
    }
    if (nodes.sortFilterLabel) {
      nodes.sortFilterLabel.textContent = overridden ? catalogSortOverrideLabel(effective) : 'Sort';
    }
  }

  function syncRegionFilterOptions() {
    if (!nodes.regionFilter) return;
    const wanted = catalogDumpRegions();
    const kids = nodes.regionFilter.options || nodes.regionFilter.children || [];
    const existing = [];
    for (let index = 0; index < kids.length; index += 1) {
      if (kids[index] && kids[index].value) existing.push(kids[index].value);
    }
    const missing = wanted.filter(token => !existing.includes(token));
    if (!missing.length && existing.length) return;
    const selected = state.filters && state.filters.region || '';
    nodes.regionFilter.replaceChildren();
    const all = element('option', '', 'All regions');
    all.value = '';
    nodes.regionFilter.appendChild(all);
    wanted.forEach(token => {
      const option = element('option', '', regionLabel(token));
      option.value = token;
      nodes.regionFilter.appendChild(option);
    });
    nodes.regionFilter.value = selected;
  }

  function syncCatalogFilters() {
    syncRegionFilterOptions();
    if (nodes.regionFilter) nodes.regionFilter.value = state.filters && state.filters.region || '';
    syncCatalogSortControl();
    if (nodes.availabilityFilter) nodes.availabilityFilter.value = state.filters && state.filters.availability || '';
    if (nodes.hidePrerelease) nodes.hidePrerelease.checked = Boolean(state.filters && state.filters.hide_prerelease);
    if (nodes.hideHacks) nodes.hideHacks.checked = Boolean(state.filters && state.filters.hide_hacks);
    if (nodes.systemFilter) {
      const selected = state.platformQuery || (state.filters && state.filters.system) || '';
      const seen = Object.create(null);
      const systems = [];
      (state.platforms || []).forEach(platform => {
        if (!platform.id || seen[platform.id]) return;
        seen[platform.id] = true;
        systems.push({ id: platform.id, label: platform.label || systemLabel(platform.id) });
      });
      (state.games || []).forEach(game => {
        if (!game.system || seen[game.system]) return;
        seen[game.system] = true;
        systems.push({ id: game.system, label: systemLabel(game.system) });
      });
      systems.sort((left, right) => left.label.localeCompare(right.label));
      nodes.systemFilter.replaceChildren();
      const all = element('option', '', 'All platforms');
      all.value = '';
      nodes.systemFilter.appendChild(all);
      systems.forEach(system => {
        const option = element('option', '', system.label);
        option.value = system.id;
        nodes.systemFilter.appendChild(option);
      });
      nodes.systemFilter.value = selected;
    }
    if (!nodes.genreFilter) return;
    const selectedGenre = state.filters && state.filters.genre || '';
    const genres = (state.facets && state.facets.genres || []).slice();
    nodes.genreFilter.replaceChildren();
    const allGenres = element('option', '', 'All genres');
    allGenres.value = '';
    nodes.genreFilter.appendChild(allGenres);
    genres.forEach(genre => {
      const option = element('option', '', genre);
      option.value = genre;
      nodes.genreFilter.appendChild(option);
    });
    nodes.genreFilter.value = selectedGenre;
    if (!nodes.yearFilter) return;
    const selectedYear = state.filters && state.filters.year || '';
    const years = (state.facets && state.facets.years || []).slice();
    nodes.yearFilter.replaceChildren();
    const allYears = element('option', '', 'All years');
    allYears.value = '';
    nodes.yearFilter.appendChild(allYears);
    years.forEach(year => {
      const option = element('option', '', year);
      option.value = year;
      nodes.yearFilter.appendChild(option);
    });
    nodes.yearFilter.value = selectedYear;
  }

  function usableArtworkHandle(handle) {
    return typeof handle === 'string' && ARTWORK_HANDLE_PATTERN.test(handle) ? handle : '';
  }

  function neutralArtwork(role) {
    const tagName = role === 'cover' ? 'span' : 'div';
    if (role === 'cover') {
      return element(tagName, `${role}-art artwork-empty`, 'No art');
    }
    return element(tagName, `${role}-art artwork-empty`);
  }

  function unavailableArtwork(role) {
    const replacement = neutralArtwork(role);
    replacement.className += ' artwork-unavailable';
    if (role === 'cover') replacement.textContent = 'Art unavailable';
    return replacement;
  }

  function replaceWithNeutralArtwork(image, role) {
    const replacement = unavailableArtwork(role);
    if (typeof image.replaceWith === 'function') {
      image.replaceWith(replacement);
      return;
    }
    image.tagName = replacement.tagName;
    image.className = replacement.className;
    image.textContent = replacement.textContent;
    if (image.attributes && typeof image.attributes.clear === 'function') image.attributes.clear();
  }

  function artworkElement(role, style, handle, loading) {
    const usable = usableArtworkHandle(handle);
    if (!usable) {
      if (role === 'cover' || !style) return neutralArtwork(role);
      return element(
        'div',
        `${role}-art palette-${style.palette} treatment-${style.treatment}`,
      );
    }
    const image = element('img', `${role}-art image-art`);
    image.setAttribute('src', artworkPath(usable));
    image.setAttribute('alt', '');
    image.setAttribute('loading', loading);
    image.addEventListener('error', () => replaceWithNeutralArtwork(image, role));
    return image;
  }

  function liveGameForID(id) {
    if (!id) return null;
    if (state.selectedLiveGame && state.selectedLiveGame.id === id) return state.selectedLiveGame;
    const listed = (state.games || []).find(item => item.id === id);
    if (listed) return listed;
    const pools = [state.selectedLiveGame].concat(state.games || []);
    for (const rail of state.homeRails || []) {
      for (const view of rail.gameViews || []) {
        if (view && view.live) {
          if (view.live.id === id) return view.live;
          pools.push(view.live);
        }
      }
    }
    for (const item of pools) {
      if (!item || !Array.isArray(item.variants)) continue;
      const variant = item.variants.find(candidate => candidate && candidate.id === id);
      if (!variant) continue;
      if (variant.group_key || !item.group_key) return variant;
      return Object.freeze({ ...variant, group_key: item.group_key });
    }
    return null;
  }

  function cardSessionPlaying(game) {
    return isSessionPlayingCard(
      state.session,
      game,
      state.sessionLiveGame || liveGameForID(state.session && state.session.game_id),
      state.sessionAuthority
    );
  }

  function appendCoverMarks(card, game) {
    const favorite = game && game.favorite === true;
    const offline = cardSourceOffline(game);
    const unreadable = cardSourceUnreadable(game);
    const playing = cardSessionPlaying(game);
    const dumpLabels = dumpFlagLabels(game);
    const labels = collectionLabels(game, state.collections);
    if (favorite) card.setAttribute('data-favorite', 'true');
    if (offline) card.setAttribute('data-unavailable', 'true');
    if (unreadable) card.setAttribute('data-invalid', 'true');
    if (playing) card.setAttribute('data-playing', 'true');
    if (!favorite && !offline && !unreadable && !playing && !dumpLabels.length && !labels.length) return;
    const marks = element('span', 'card-marks');
    if (offline) marks.appendChild(element('span', 'card-mark card-mark-offline', 'Offline'));
    if (unreadable) marks.appendChild(element('span', 'card-mark card-mark-invalid', 'Unreadable'));
    if (playing) marks.appendChild(element('span', 'card-mark card-mark-playing', 'Playing'));
    dumpLabels.forEach(label => {
      marks.appendChild(element('span', `card-mark card-mark-dump card-mark-${label.toLowerCase()}`, label));
    });
    if (labels.length) {
      marks.appendChild(element('span', 'card-mark card-mark-collection', labels[0]));
      if (labels.length > 1) {
        marks.appendChild(element('span', 'card-mark card-mark-collection-more', `+${labels.length - 1}`));
      }
    }
    if (favorite) marks.appendChild(element('span', 'card-mark card-mark-favorite', 'Favorite'));
    card.appendChild(marks);
    return marks;
  }

  function setCardMarksClearance(card, marks) {
    if (!card || !marks || String(card.className || '').includes('game-row')) return;
    const height = Number(marks.offsetHeight) || 0;
    if (!(height > 0) || !card.style) return;
    if (typeof card.style.setProperty === 'function') {
      card.style.setProperty('--card-marks-clearance', `${height}px`);
      return;
    }
    card.style['--card-marks-clearance'] = `${height}px`;
  }

  function scheduleCardMarksClearance(card, marks) {
    setCardMarksClearance(card, marks);
    const afterLayout = typeof root.requestAnimationFrame === 'function'
      ? root.requestAnimationFrame.bind(root)
      : (typeof root.setTimeout === 'function' ? fn => root.setTimeout(fn, 0) : null);
    if (afterLayout) afterLayout(() => setCardMarksClearance(card, marks));
    const Observer = root.ResizeObserver;
    if (typeof Observer !== 'function') return;
    const observer = new Observer(() => setCardMarksClearance(card, marks));
    observer.observe(card);
    cardMarksObservers.push(observer);
  }

  function renderCard(view, liveGame, parent, pane, homeCoord) {
    const game = view.live;
    const play = cardPlay(game);
    const presentation = view.presentation;
    const selected = isSelectedGame(state.selectedLiveGame, game);
    const homeSelected = pane !== 'home' || !homeCoord
      || (homeFocus.rail === homeCoord.rail && homeFocus.card === homeCoord.card);
    const showSelected = selected && homeSelected;
    const listRow = isListLayout() && pane !== 'home';
    const card = element('button', 'game-card' + (listRow ? ' game-row' : '') + (showSelected ? ' selected' : ''));
    card.type = 'button';
    card.setAttribute('aria-pressed', String(selected));
    card.setAttribute('data-game-id', game.id);
    card.setAttribute('data-system', game.system);
    card.setAttribute('data-state', game.state || '');
    const coverHandle = presentation.coverArtworkHandle || game.cover;
    const cover = artworkElement('cover', presentation.cover, coverHandle, 'eager');
    card.appendChild(cover);
    let coverMarks = null;
    if (listRow) {
      const body = element('span', 'game-row-body');
      body.appendChild(element('h3', '', cardTitle(game)));
      const bits = [systemLabel(game.system)];
      const year = (game && game.year) || catalogYear(view);
      if (year && year !== '—') bits.push(year);
      const genre = catalogGenre(view);
      if (genre) bits.push(genre);
      const studio = catalogStudio(view);
      if (studio) bits.push(studio);
      const players = catalogPlayers(view);
      if (players) bits.push(players);
      dumpFlagLabels(game).forEach(label => bits.push(label));
      const labels = collectionLabels(game, state.collections);
      if (labels.length) bits.push(labels[0]);
      if (labels.length > 1) bits.push(`+${labels.length - 1}`);
      bits.push(coverStatusLabel(game, play));
      body.appendChild(element('p', 'game-meta', bits.join(' · ')));
      if (game.favorite === true) body.appendChild(element('p', 'game-row-favorite', 'Favorite'));
      if (game.variant_count > 1) {
        body.appendChild(element('p', 'game-meta game-meta-variant', `${game.variant_count} versions`));
      }
      card.appendChild(body);
    } else {
      card.appendChild(element('h3', '', cardTitle(game)));
      card.appendChild(element('p', 'game-meta', coverHoverMeta(game, view, play)));
      if (presentation.isFallback) {
        card.appendChild(element('p', 'fallback-note', 'Using local catalog data'));
      } else {
        const subtitle = [catalogStudio(view), catalogPlayers(view)].filter(Boolean).join(' · ');
        if (subtitle) card.appendChild(element('p', 'game-studio', subtitle));
      }
      if (game.variant_count > 1) {
        card.appendChild(element('p', 'game-meta game-meta-variant', `${game.variant_count} versions`));
      }
      coverMarks = appendCoverMarks(card, game);
    }
    if (game.title && cardTitle(game) !== game.title) card.setAttribute('title', game.title);
    card.tabIndex = showSelected || (!state.selectedLiveGame && !gameCardNodes().length && !(parent && parent.children && parent.children.length)) ? 0 : -1;
    card.addEventListener('click', () => {
      closeGameActionsMenu({ restoreFocus: false });
      keyboardPane = pane || 'grid';
      if (pane === 'home' && homeCoord) homeFocus = { rail: homeCoord.rail, card: homeCoord.card };
      return selectGame(liveGame.id);
    });
    card.addEventListener('contextmenu', event => {
      if (event) event.preventDefault?.();
      openGameActionsMenu(card, event);
    });
    (parent || nodes.list).appendChild(card);
    if (coverMarks) scheduleCardMarksClearance(card, coverMarks);
  }

  // Cards resolve against the catalog the play pane uses. The lookup is built
  // once per catalog snapshot, not once per card.
  let cardPlayCache = null;
  function cardPlay(game) {
    const titles = state.libraryTitles;
    const games = state.games;
    const extra = state.playOptionRows;
    if (!cardPlayCache || cardPlayCache.titles !== titles || cardPlayCache.games !== games || cardPlayCache.extra !== extra) {
      cardPlayCache = { titles, games, extra, lookup: playLookup(titles, [...(games || []), ...(extra || [])]) };
    }
    return resolvePlay(game, titles, state.playPicks, null, '', cardPlayCache.lookup);
  }

  function launchControl(game) {
    const resolved = resolvePlay(game, state.libraryTitles, state.playPicks,
      [...state.games, ...state.playOptionRows], state.playOptionState);
    const subject = resolved.game || game;
    const play = playAvailability(subject, { ...resolved.choice, resolutionError: state.playOptionError });
    const label = play.state === 'needs_choice' ? 'Choose' : 'Play';
    if (play.state === 'checking') {
      return { label, reason: play.reason, enabled: false };
    }
    if (play.state === 'needs_choice') {
      return { label, reason: play.reason, enabled: true };
    }
    if (play.state !== 'ready') {
      return { label: 'Play', reason: play.reason, enabled: false };
    }
    if (!subject) return { label: 'Play', reason: launchBlockReason(subject), enabled: false };
    const blocked = launchBlockReason(subject);
    if (blocked) return { label: 'Play', reason: blocked, enabled: false };
    if (state.activeMutation) {
      return { label, reason: 'A session transition is already in progress.', enabled: false };
    }
    if (state.sessionStarted && !state.session) {
      return {
        label,
        reason: state.sessionPhase === 'unavailable'
          ? 'Session status is unavailable; retry before launching.'
          : 'Session status is not ready; wait for the host check to finish.',
        enabled: false,
      };
    }
    if (state.sessionStarted && !['idle', 'stopped', 'active'].includes(state.sessionPhase)) {
      return {
        label,
        reason: state.sessionPhase === 'malformed'
          ? 'Session status was malformed; retry before launching.'
          : 'The current session transition must finish before launching.',
        enabled: false,
      };
    }
    if (state.session && state.session.state === 'active' && state.session.game_id === subject.id) {
      return { label, reason: 'Already playing.', enabled: false };
    }
    if (state.session && state.session.state === 'active') {
      return { label: 'Play instead', reason: '', enabled: true };
    }
    return { label, reason: '', enabled: true };
  }

  function renderDetail(gameView, liveGame) {
    const game = gameView ? gameView.live : null;
    const presentation = gameView ? gameView.presentation : null;
    nodes.detailContent.replaceChildren();
    nodes.launchActions.replaceChildren();
    updateLaunchStatus();
    if (!game) {
      nodes.detailContent.appendChild(element('p', 'eyebrow', 'Now viewing'));
    } else {
      const backdrop = artworkElement('backdrop', presentation.backdrop, presentation.backdropArtworkHandle, 'eager');
      nodes.detailContent.appendChild(backdrop);
      const hero = element('div', 'detail-hero');
      const coverHandle = presentation.coverArtworkHandle || game.cover;
      hero.appendChild(artworkElement('cover', presentation.cover, coverHandle, 'eager'));
      const heroCopy = element('div', 'detail-hero-copy');
      if (presentation.logoHandle) heroCopy.appendChild(artworkElement('logo', null, presentation.logoHandle, 'lazy'));
      hero.appendChild(heroCopy);
      nodes.detailContent.appendChild(hero);
      nodes.detailContent.appendChild(element('p', 'eyebrow', 'Game'));
    }
    const heading = element('h2', '', detailHeading(game));
    heading.id = 'detail-heading';
    nodes.detailContent.appendChild(heading);
    if (!game) {
      nodes.detailContent.appendChild(element('p', 'muted', 'Choose a game.'));
      return;
    }
    const summary = catalogSummary(gameView);
    if (summary) nodes.detailContent.appendChild(element('p', 'detail-summary', summary));
    if (presentation.isFallback) {
      nodes.detailContent.appendChild(element('p', 'fallback-note', 'Using local catalog data'));
      nodes.detailContent.appendChild(element('p', 'sr-only', 'metadata_fallback'));
    }
    if (presentation.attribution) nodes.detailContent.appendChild(element('p', 'attribution', presentation.attribution));
    const detailGame = liveGame || game;
    const resolvedPlay = resolvePlay(detailGame, state.libraryTitles, state.playPicks,
      [...state.games, ...state.playOptionRows], state.playOptionState);
    const shownPlay = playAvailability(resolvedPlay.game || detailGame,
      { ...resolvedPlay.choice, resolutionError: state.playOptionError });
    const facts = element('div', 'detail-facts');
    const factRows = [
      [systemLabel(game.system), 'System'],
      [shownPlay.label, 'Status'],
      [sourceKindLabel(liveGame || game), 'Source'],
      [catalogYear(gameView), 'Year'],
      [catalogGenre(gameView), 'Genre'],
      [catalogStudio(gameView), 'Studio'],
      [catalogPlayers(gameView), 'Players'],
    ];
    dumpIdentityFacts(detailGame).forEach(fact => factRows.push([fact.value, fact.label]));
    const labels = collectionLabels(detailGame, state.collections);
    if (labels.length) factRows.push([labels.join(', '), 'Collections']);
    factRows
      .filter(([value]) => value)
      .forEach(([value, label]) => {
      const fact = element('div', 'detail-fact');
      fact.appendChild(element('strong', '', value));
      fact.appendChild(element('span', '', label));
      facts.appendChild(fact);
      });
    nodes.detailContent.appendChild(facts);
    const favorite = element('button', 'button secondary favorite-button', game.favorite ? 'Favorited' : 'Favorite');
    favorite.type = 'button';
    favorite.id = 'favorite-game';
    favorite.addEventListener('click', () => controller.toggleFavorite(game.id));
    nodes.detailContent.appendChild(favorite);
    const membershipReady = Boolean(
      game
      && detailGame
      && game.id === detailGame.id
      && (
        state.detailState === 'populated'
        || (state.games || []).some(item => item && item.id === detailGame.id)
      )
    );
    const membership = membershipReady
      ? (Array.isArray(detailGame.collections) ? detailGame.collections : [])
      : null;
    (state.collections || []).forEach(collection => {
      const member = Boolean(membership && membership.includes(collection.id));
      const toggle = element(
        'button',
        'button secondary collection-member-button',
        membership
          ? (member ? `Remove from ${collection.name}` : `Add to ${collection.name}`)
          : collection.name,
      );
      toggle.type = 'button';
      toggle.id = `collection-member-${collection.id}`;
      toggle.setAttribute('data-collection', collection.id);
      if (!membershipReady) {
        toggle.disabled = true;
        nodes.detailContent.appendChild(toggle);
        return;
      }
      toggle.setAttribute('data-game-id', detailGame.id);
      toggle.addEventListener('click', () => controller.toggleCollectionMember(collection.id, detailGame.id));
      nodes.detailContent.appendChild(toggle);
    });
    const variants = Array.isArray(game.variants) ? game.variants : [];
    const backendOptions = resolvedPlay.options;
    if (backendOptions.length > 1) {
      const label = element('label', 'filter-label', 'How to play');
      const select = element('select');
      select.id = 'play-backend';
      const pickedID = resolvedPlay.choice.needsChoice ? '' : (resolvedPlay.game && resolvedPlay.game.id) || '';
      const chosen = backendOptions.some(option => option.source_game_id === pickedID) ? pickedID : '';
      if (!chosen) {
        const placeholder = element('option', '', 'Choose how to play');
        placeholder.value = '';
        placeholder.selected = true;
        select.appendChild(placeholder);
      }
      backendOptions.forEach(option => {
        const optionEl = element('option', '', backendOptionLabel(option));
        optionEl.value = option.source_game_id;
        if (option.source_game_id === chosen) optionEl.selected = true;
        select.appendChild(optionEl);
      });
      select.value = chosen;
      select.addEventListener('change', () => {
        if (!select.value) return;
        return controller.chooseBackend(select.value);
      });
      label.appendChild(select);
      nodes.detailContent.appendChild(label);
    }
    if (variants.length > 1) {
      const label = element('label', 'filter-label', 'Version');
      const select = element('select');
      select.id = 'game-version';
      variants.forEach(variant => {
        const option = element('option', '', variantLabel(variant, variants));
        option.value = variant.id;
        if (variant.id === game.id) option.selected = true;
        select.appendChild(option);
      });
      select.addEventListener('change', () => selectGame(select.value));
      label.appendChild(select);
      nodes.detailContent.appendChild(label);
    }
    if (presentation.marqueeHandle) {
      nodes.detailContent.appendChild(artworkElement('marquee', null, presentation.marqueeHandle, 'lazy'));
    }
    if (presentation.screenshotHandles && presentation.screenshotHandles.length) {
      const stills = element('div', 'extra-stills');
      presentation.screenshotHandles.forEach(handle => stills.appendChild(artworkElement('screenshot', null, handle, 'lazy')));
      nodes.detailContent.appendChild(stills);
    }
    if (presentation.videoHandle && !reducedMotion()) {
      const video = element('video', 'detail-video');
      video.setAttribute('src', mediaPath(presentation.videoHandle));
      video.muted = true;
      video.autoplay = true;
      video.loop = true;
      video.setAttribute('controls', '');
      video.setAttribute('muted', '');
      video.setAttribute('playsinline', '');
      nodes.detailContent.appendChild(video);
    }
    if (state.detailState === 'detail_error') {
      nodes.launchActions.appendChild(element('p', 'status-message error', 'The live detail could not be refreshed.'));
      nodes.launchActions.appendChild(retryButton('Retry detail', () => refreshDetail(liveGame)));
      return;
    }
    if (state.launchState === 'launching') {
      nodes.launchActions.appendChild(element('p', 'status-message', 'launching: preparing the selected live game…'));
    }
    if (state.launchState === 'launch_success') {
      nodes.launchActions.appendChild(element('p', 'status-message success', 'launch_success: session accepted by the local host.'));
    }
    if (state.launchState === 'launch_error') {
      const failure = element('p', 'status-message error', state.launchMessage);
      failure.setAttribute('role', 'alert');
      nodes.launchActions.appendChild(failure);
      nodes.launchActions.appendChild(retryButton('Retry launch', launchSelected));
    }
    const control = launchControl(liveGame);
    const reason = element('p', 'launch-reason', control.reason);
    reason.id = 'launch-reason';
    const launch = element('button', 'button', control.label);
    launch.type = 'button';
    launch.id = 'launch-game';
    launch.disabled = !control.enabled;
    if (control.reason) launch.setAttribute('aria-describedby', reason.id);
    launch.addEventListener('click', () => {
      keyboardPane = 'detail';
      if (control.label === 'Choose') {
        const picker = nodes.detailContent.querySelector && nodes.detailContent.querySelector('#play-backend');
        if (picker) focusWithoutScroll(picker);
        return;
      }
      return launchSelected();
    });
    nodes.launchActions.appendChild(launch);
    nodes.launchActions.appendChild(reason);
  }

  function loadCatalog() {
    return controller.reloadVisibleCatalog(nodes.search.value);
  }

  function cancelPendingSearch() {
    if (!searchTimer) return;
    root.clearTimeout(searchTimer);
    searchTimer = null;
  }

  function navigateLibrary(action, commitSearch) {
    cancelPendingSearch();
    if (commitSearch) {
      controller.adoptSearchQuery(nodes.search && nodes.search.value);
    } else if (nodes.search) {
      nodes.search.value = controller.getState().query || '';
    }
    return action();
  }

  function searchFromInput() {
    return controller.searchVisibleCatalog(nodes.search.value);
  }

  function loadSession() {
    return controller.loadSession();
  }

  function refreshDetail(game) {
    return controller.refreshDetail(game);
  }

  function selectGame(game) {
    return controller.selectGame(game);
  }

  function launchSelected() {
    return controller.launchSelected();
  }

  function stopSession() {
    return controller.stopSession();
  }

  function attachInput() {
    return controller.attachInput();
  }

  function detachInput() {
    return controller.detachInput();
  }

  function focusWithoutScroll(node) {
    if (node && typeof node.focus === 'function') node.focus({ preventScroll: true });
  }

  function scrollHomeCardIntoView(node) {
    if (!node || typeof node.scrollIntoView !== 'function') return;
    if (!String(node.className || '').includes('game-card')) return;
    try {
      node.scrollIntoView({ block: 'nearest', inline: 'nearest' });
    } catch (_) {
      try { node.scrollIntoView(); } catch (__) { /* ignore */ }
    }
  }

  function libraryNavChanged(previous, next) {
    if (!previous) return true;
    return previous.collection !== next.collection
      || previous.platformQuery !== next.platformQuery
      || previous.libraryView !== next.libraryView
      || previous.platforms !== next.platforms
      || previous.collections !== next.collections;
  }

  function homeFocusFromRails(rails, selectedGame, previousFocus) {
    const rows = Array.isArray(rails) ? rails : [];
    if (selectedGame) {
      const prevRail = Math.max(0, Number(previousFocus && previousFocus.rail) || 0);
      const prevCard = Math.max(0, Number(previousFocus && previousFocus.card) || 0);
      const prevViews = rows[prevRail] && rows[prevRail].gameViews ? rows[prevRail].gameViews : [];
      const prevLive = prevViews[prevCard] && prevViews[prevCard].live;
      if (prevLive && isSelectedGame(selectedGame, prevLive)) {
        return { rail: prevRail, card: prevCard };
      }
      for (let rail = 0; rail < rows.length; rail += 1) {
        const views = rows[rail] && rows[rail].gameViews ? rows[rail].gameViews : [];
        const card = views.findIndex(view => view && view.live && isSelectedGame(selectedGame, view.live));
        if (card >= 0) return { rail, card };
      }
    }
    return { rail: 0, card: 0 };
  }

  function syncHomeFocus(next) {
    if (!next || next.libraryView !== 'home' || next.catalogState !== 'populated') return;
    if (!next.homeRails || !next.homeRails.length) return;
    homeFocus = homeFocusFromRails(next.homeRails, next.selectedLiveGame, homeFocus);
  }

  function handleStateChange(next) {
    const previous = state;
    state = next;
    if (gameActionsMenuIsOpen() && libraryNavChanged(previous, next)) {
      closeGameActionsMenu({ restoreFocus: false });
    }
    if (next.connection) {
      const presentation = connectionPresentation(next.connection);
      setHealth(presentation.text, `host-status connection-${presentation.state}`);
    } else if (next.hostState === 'ready') setHealth('Local host ready', 'host-status');
    if (next.hostState === 'unavailable') setHealth('Catalog unavailable', 'host-status');
    syncHomeFocus(next);
    renderCatalog();
    if (libraryNavChanged(previous, next)) renderLibraryNav();
    if (controller && typeof controller.observeVisibleCovers === 'function') controller.observeVisibleCovers();
    renderDetail(state.selectedGameView, state.selectedLiveGame);
    renderSession();
    if (!attractActive) resetAttractTimer();
    if (previous && previous.activeMutation !== 'launch' && next.activeMutation === 'launch') {
      focusWithoutScroll(nodes.sessionPanel);
    }
    if (previous && previous.activeMutation === 'stop' && next.sessionPhase === 'stopped') {
      if (next.playOriginPane === 'home' || next.playOriginPane === 'grid' || next.playOriginPane === 'detail') {
        keyboardPane = next.playOriginPane;
        forceKeyboardRestore = true;
      } else {
        focusWithoutScroll(refreshSessionButton);
      }
    }
    if ((keyboardPane === 'grid' || keyboardPane === 'home') && !next.selectedLiveGame && next.catalogState === 'populated' && next.gameViews && next.gameViews.length) {
      forceKeyboardRestore = true;
      controller.selectGame(next.gameViews[0].live.id);
      return;
    }
    restoreKeyboardFocus();
  }

  function attractIsDisabled() {
    return root.FogCastAttractDisabled === true;
  }

  let attractTimer = null;
  let attractCycleTimer = null;
  let attractItems = [];
  let attractIndex = 0;
  let attractActive = false;

  function currentAttractIdleMs() {
    if (Number(root.FogCastAttractIdleMs) > 0) {
      return Math.min(Number(root.FogCastAttractIdleMs), MAX_ATTRACT_IDLE_MS);
    }
    const seconds = Number(state && state.attractIdleSeconds);
    const ms = seconds > 0 ? seconds * 1000 : 60000;
    if (!Number.isFinite(ms) || ms < 1) return 60000;
    return ms > MAX_ATTRACT_IDLE_MS ? MAX_ATTRACT_IDLE_MS : ms;
  }

  function currentAttractCycleMs() {
    if (Number(root.FogCastAttractCycleMs) > 0) return Number(root.FogCastAttractCycleMs);
    return reducedMotion() ? 8000 : 12000;
  }

  function reducedMotion() {
    return Boolean(root.matchMedia && root.matchMedia('(prefers-reduced-motion: reduce)').matches);
  }

  function clearAttractCycle() {
    if (attractCycleTimer && typeof root.clearTimeout === 'function') {
      root.clearTimeout(attractCycleTimer);
      attractCycleTimer = null;
    }
  }

  function hideAttract() {
    attractActive = false;
    clearAttractCycle();
    if (!nodes.attract) return;
    nodes.attract.hidden = true;
    if (nodes.attractStage) nodes.attractStage.replaceChildren();
    if (nodes.attractTitle) nodes.attractTitle.textContent = '';
  }

  function scheduleAttractAdvance() {
    clearAttractCycle();
    if (!attractActive || attractItems.length < 2 || typeof root.setTimeout !== 'function') return;
    attractCycleTimer = root.setTimeout(() => {
      attractCycleTimer = null;
      if (!attractActive || attractItems.length < 2) return;
      attractIndex = (attractIndex + 1) % attractItems.length;
      showAttractItem();
    }, currentAttractCycleMs());
  }

  function showAttractItem() {
    if (!nodes.attract || !nodes.attractStage || !attractItems.length) return;
    const item = attractItems[attractIndex % attractItems.length];
    nodes.attract.hidden = false;
    nodes.attractTitle.textContent = item.title || '';
    nodes.attractStage.replaceChildren();
    if (item.video && !reducedMotion()) {
      const video = element('video', 'attract-video');
      video.setAttribute('src', mediaPath(item.video));
      video.muted = true;
      video.autoplay = true;
      video.loop = attractItems.length < 2;
      video.setAttribute('playsinline', '');
      nodes.attractStage.appendChild(video);
      if (typeof video.play === 'function') video.play().catch(() => {});
      scheduleAttractAdvance();
      return;
    }
    const handle = item.cover || item.backdrop || item.marquee;
    if (handle) nodes.attractStage.appendChild(artworkElement('cover', null, handle, 'eager'));
    scheduleAttractAdvance();
  }

  async function enterAttract() {
    if (attractIsDisabled() || attractActive || settingsIsOpen() || coreLibraryIsOpen() || !nodes.attract) return;
    closeGameActionsMenu({ restoreFocus: false });
    try {
      const playlist = await controller.loadAttract(24);
      if (attractIsDisabled() || attractActive || settingsIsOpen() || coreLibraryIsOpen() || !nodes.attract) return;
      attractItems = playlist.items || [];
      if (!attractItems.length) return;
      attractIndex = 0;
      attractActive = true;
      showAttractItem();
    } catch (_) {
      attractActive = false;
    }
  }

  function resetAttractTimer() {
    if (attractTimer && typeof root.clearTimeout === 'function') {
      root.clearTimeout(attractTimer);
      attractTimer = null;
    }
    if (attractActive) hideAttract();
    if (attractIsDisabled() || settingsIsOpen() || coreLibraryIsOpen() || !nodes.attract || !attractIdleHydrated) return;
    if (typeof root.setTimeout !== 'function') return;
    attractTimer = root.setTimeout(enterAttract, currentAttractIdleMs());
  }

  async function hydrateAttractIdle() {
    try {
      await controller.loadSettings();
    } catch (_) {
      /* keep the last known idle */
    }
    attractIdleHydrated = true;
    resetAttractTimer();
  }

  function exitAttract() {
    if (!attractActive) {
      resetAttractTimer();
      return;
    }
    hideAttract();
    resetAttractTimer();
  }

  function settingsIsOpen() {
    return Boolean(nodes.settings && nodes.settings.hidden === false);
  }

  function coreLibraryIsOpen() {
    const panel = document.getElementById('core-library');
    return Boolean(panel && panel.hidden === false);
  }

  function isSettingsTarget(target) {
    let node = target;
    while (node) {
      const id = node.id;
      if (node === nodes.settings
        || id === 'settings'
        || id === 'close-settings'
        || id === 'save-settings'
        || id === 'settings-attract-idle'
        || id === 'settings-preferred-regions'
        || id === 'settings-video-profile') {
        return true;
      }
      node = node.parentNode;
    }
    return false;
  }

  function settingsFocusables() {
    const fixed = [
      nodes.settingsAttractIdle,
      nodes.settingsPreferredRegions,
      nodes.settingsVideoProfile,
      nodes.addLibrary,
      nodes.settingsSelectedTarget,
      nodes.addTarget,
    ];
    const dynamic = [];
    for (const container of [nodes.settingsLibraries, nodes.settingsTargets]) {
      if (!container || typeof container.querySelectorAll !== 'function') continue;
      dynamic.push(...Array.from(container.querySelectorAll('.settings-field')));
      dynamic.push(...Array.from(container.querySelectorAll('.settings-remove')));
    }
    return fixed.concat(dynamic, [nodes.saveSettings, nodes.closeSettings])
      .filter(node => node && !node.disabled && node.hidden !== true);
  }

  function setSettingsChromeInert(inert) {
    const launcher = typeof document.getElementById === 'function' ? document.getElementById('launcher') : null;
    if (launcher) launcher.inert = Boolean(inert);
    if (nodes.attract) nodes.attract.inert = Boolean(inert);
  }

  function wrapSettingsFocus(event) {
    const focusables = settingsFocusables();
    event.preventDefault?.();
    if (!focusables.length) return;
    const active = typeof document !== 'undefined' ? document.activeElement : null;
    const index = focusables.indexOf(active);
    if (event.shiftKey) {
      focusWithoutScroll(index <= 0 ? focusables[focusables.length - 1] : focusables[index - 1]);
      return;
    }
    focusWithoutScroll(index < 0 || index >= focusables.length - 1 ? focusables[0] : focusables[index + 1]);
  }

  function bumpSettingsGeneration() {
    settingsGeneration += 1;
    return settingsGeneration;
  }

  function touchSettings(section) {
    settingsTouched.add(section);
    bumpSettingsGeneration();
  }

  // touchSettingsRow marks one library or target row as edited, so a held
  // settings GET refills every other row of that section.
  function touchSettingsRow(row, section) {
    row._fogcastTouched = true;
    touchSettings(section);
  }

  function settingsRowKey(row, section) {
    if (!row) return '';
    return section === 'libraries' ? row.getAttribute('data-library-id') || '' : row._fogcastOriginalName || '';
  }

  // mergeSettingsRows rebuilds a touched section from the GET: edited rows
  // keep the user's values, rows the user removed stay out, rows added in
  // this form follow, and every other row comes from the response.
  function mergeSettingsRows(container, section, items, keyOf, render) {
    const current = Array.from(container.children);
    const edited = new Map();
    const added = [];
    current.forEach(row => {
      if (!row._fogcastTouched) return;
      const key = settingsRowKey(row, section);
      if (key) edited.set(key, row);
      else added.push(row);
    });
    const removed = settingsRemovedRows[section];
    const seen = new Set();
    const rows = [];
    items.forEach(item => {
      const key = keyOf(item);
      if (key && removed.has(key)) return;
      if (key) seen.add(key);
      rows.push((key && edited.get(key)) || render(item));
    });
    edited.forEach((row, key) => {
      if (!seen.has(key)) rows.push(row);
    });
    container.replaceChildren(...rows, ...added);
  }

  function settingsRequestExpired(generation) {
    return generation !== settingsGeneration || !settingsIsOpen();
  }

  function settingsField(labelText, field) {
    const label = element('label', 'filter-label');
    label.appendChild(element('span', '', labelText));
    field.className = `${field.className || ''} settings-field`.trim();
    label.appendChild(field);
    return label;
  }

  function removeSettingsRow(container, row) {
    if (!container || !row) return;
    container.replaceChildren(...Array.from(container.children).filter(child => child !== row));
    const section = container === nodes.settingsLibraries ? 'libraries' : 'targets';
    const key = settingsRowKey(row, section);
    if (key) settingsRemovedRows[section].add(key);
    touchSettings(section);
  }

  function renderLibraryRow(library, systems) {
    const row = element('div', 'settings-row settings-library-row');
    row.setAttribute('data-library-id', library && library.id ? library.id : '');
    const system = element('select', 'settings-library-system');
    for (const choice of systems) {
      const option = element('option', '', choice.label);
      option.value = choice.id;
      system.appendChild(option);
    }
    system.value = library && library.system ? library.system : (systems[0] && systems[0].id) || '';
    const root = element('input', 'settings-library-root');
    root.type = 'text';
    root.autocomplete = 'off';
    root.spellcheck = false;
    root.value = library && library.root ? library.root : '';
    const remove = element('button', 'button secondary compact settings-remove', 'Remove');
    remove.type = 'button';
    remove.addEventListener('click', () => removeSettingsRow(nodes.settingsLibraries, row));
    system.addEventListener('change', () => touchSettingsRow(row, 'libraries'));
    root.addEventListener('input', () => touchSettingsRow(row, 'libraries'));
    row._fogcastFields = { system, root };
    row.appendChild(settingsField('System', system));
    row.appendChild(settingsField('Folder', root));
    row.appendChild(remove);
    return row;
  }

  function refreshSelectedTargetOptions(selected) {
    if (!nodes.settingsSelectedTarget) return;
    const names = nodes.settingsTargets
      ? Array.from(nodes.settingsTargets.children).map(row => row._fogcastFields && row._fogcastFields.name.value).filter(Boolean)
      : [];
    nodes.settingsSelectedTarget.replaceChildren(...names.map(name => {
      const option = element('option', '', name);
      option.value = name;
      return option;
    }));
    nodes.settingsSelectedTarget.value = names.includes(selected) ? selected : (names[0] || '');
  }

  function targetSettingsRowByName(name) {
    if (!nodes.settingsTargets) return null;
    return Array.from(nodes.settingsTargets.children).find(row => (
      row._fogcastFields && row._fogcastFields.name.value === name
    )) || null;
  }

  function renderTargetRow(target) {
    const row = element('div', 'settings-row settings-target-row');
    const name = element('input', 'settings-target-name');
    name.type = 'text';
    name.autocomplete = 'off';
    name.spellcheck = false;
    name.value = target && target.name ? target.name : '';
    const address = element('input', 'settings-target-address');
    address.type = 'url';
    address.autocomplete = 'off';
    address.spellcheck = false;
    address.value = target && target.address ? target.address : '';
    const agent = element('input', 'settings-target-agent');
    agent.type = 'password';
    agent.autocomplete = 'new-password';
    agent.value = '';
    agent.placeholder = target && target.agent_configured ? 'Stored' : 'Optional while disabled';
    const clearAgent = element('button', 'button secondary compact settings-field settings-clear-agent', 'Clear agent');
    clearAgent.type = 'button';
    clearAgent.hidden = !(target && target.agent_configured);
    const enabled = element('input', 'settings-target-enabled');
    enabled.type = 'checkbox';
    enabled.className = `${enabled.className || ''} settings-field`.trim();
    enabled.checked = Boolean(target && target.enabled);
    const enabledLabel = element('label', 'settings-enabled');
    enabledLabel.appendChild(enabled);
    enabledLabel.appendChild(element('span', '', 'Enabled'));
    const remove = element('button', 'button secondary compact settings-remove', 'Remove');
    remove.type = 'button';
    remove.addEventListener('click', () => {
      const selected = nodes.settingsSelectedTarget && nodes.settingsSelectedTarget.value;
      if (settingsSelectedTargetRow === row) settingsSelectedTargetRow = null;
      removeSettingsRow(nodes.settingsTargets, row);
      refreshSelectedTargetOptions(selected);
      if (!settingsSelectedTargetRow) {
        settingsSelectedTargetRow = targetSettingsRowByName(nodes.settingsSelectedTarget && nodes.settingsSelectedTarget.value);
      }
    });
    name.addEventListener('input', () => {
      const selected = nodes.settingsSelectedTarget && nodes.settingsSelectedTarget.value;
      const selectedRow = settingsSelectedTargetRow;
      const nextSelected = selectedRow === row ? name.value : selected;
      refreshSelectedTargetOptions(nextSelected);
      if (selectedRow && nodes.settingsTargets && Array.from(nodes.settingsTargets.children).includes(selectedRow)) {
        settingsSelectedTargetRow = selectedRow;
      } else {
        settingsSelectedTargetRow = targetSettingsRowByName(nodes.settingsSelectedTarget && nodes.settingsSelectedTarget.value);
      }
      touchSettingsRow(row, 'targets');
      if (selectedRow === row) settingsTouched.add('selectedTarget');
    });
    address.addEventListener('input', () => touchSettingsRow(row, 'targets'));
    row._fogcastAgentDirty = false;
    row._fogcastAgentClear = false;
    agent.addEventListener('input', () => {
      row._fogcastAgentDirty = agent.value !== '';
      row._fogcastAgentClear = false;
      clearAgent.textContent = 'Clear agent';
      touchSettingsRow(row, 'targets');
    });
    clearAgent.addEventListener('click', () => {
      row._fogcastAgentClear = !row._fogcastAgentClear;
      row._fogcastAgentDirty = row._fogcastAgentClear;
      agent.value = '';
      agent.placeholder = row._fogcastAgentClear ? 'Will clear' : 'Stored';
      clearAgent.textContent = row._fogcastAgentClear ? 'Keep agent' : 'Clear agent';
      touchSettingsRow(row, 'targets');
    });
    enabled.addEventListener('change', () => touchSettingsRow(row, 'targets'));
    const prepare = element('button', 'button secondary compact settings-prepare', target && target.target_id ? 'Identity ready' : 'Prepare identity');
    prepare.type = 'button';
    prepare.disabled = Boolean(target && target.target_id);
    prepare.addEventListener('click', async () => {
	  if (settingsGeneration !== settingsCleanGeneration) {
		if (nodes.settingsMessage) nodes.settingsMessage.textContent = 'Save settings before preparing a target identity.';
		return;
	  }
      const generation = settingsGeneration;
      prepare.disabled = true;
      if (nodes.settingsMessage) nodes.settingsMessage.textContent = '';
      try {
        await controller.prepareTarget(name.value);
        if (settingsRequestExpired(generation)) return;
        fillSettingsForm(controller.getState().librarySettings);
        if (nodes.settingsMessage) nodes.settingsMessage.textContent = 'Target identity prepared.';
      } catch (error) {
        if (!settingsRequestExpired(generation) && nodes.settingsMessage) {
          nodes.settingsMessage.textContent = privacyMessage(error, 'Target identity could not be prepared.');
          prepare.disabled = false;
        }
      }
    });
    row._fogcastFields = { name, address, agent, clearAgent, enabled, prepare };
    row._fogcastOriginalName = target && target.name ? target.name : '';
    row.appendChild(settingsField('Name', name));
    row.appendChild(settingsField('Address', address));
    row.appendChild(settingsField('Agent', agent));
    row.appendChild(clearAgent);
    row.appendChild(enabledLabel);
    row.appendChild(prepare);
    row.appendChild(remove);
    return row;
  }

  function addLibrarySettingsRow() {
    if (!nodes.settingsLibraries) return;
    const settings = controller.getState().librarySettings;
    const systems = settings && Array.isArray(settings.systems) ? settings.systems : [];
    const row = renderLibraryRow({}, systems);
    nodes.settingsLibraries.appendChild(row);
    touchSettingsRow(row, 'libraries');
  }

  function addTargetSettingsRow() {
    if (!nodes.settingsTargets) return;
    const used = new Set(Array.from(nodes.settingsTargets.children).map(row => row._fogcastFields && row._fogcastFields.name.value));
    let index = nodes.settingsTargets.children.length + 1;
    let name = `target-${index}`;
    while (used.has(name)) {
      index += 1;
      name = `target-${index}`;
    }
    const row = renderTargetRow({ name, enabled: false, agent_configured: false });
    row._fogcastOriginalName = '';
    nodes.settingsTargets.appendChild(row);
    refreshSelectedTargetOptions(nodes.settingsSelectedTarget && nodes.settingsSelectedTarget.value);
    touchSettingsRow(row, 'targets');
  }

  function fillSettingsForm(settings, preserveTouched = false) {
    const untouched = section => !preserveTouched || !settingsTouched.has(section);
    if (nodes.settingsVideoProfile && untouched('video')) nodes.settingsVideoProfile.value = (settings && settings.video_profile) || 'direct';
    if (nodes.settingsAttractIdle && untouched('attract')) {
      nodes.settingsAttractIdle.value = String((settings && settings.attract_idle_seconds) || state.attractIdleSeconds || 60);
    }
    if (nodes.settingsPreferredRegions && untouched('regions')) {
      const regions = settings && Array.isArray(settings.preferred_regions) ? settings.preferred_regions : [];
      nodes.settingsPreferredRegions.value = regions.join(', ');
    }
    const systems = settings && Array.isArray(settings.systems) ? settings.systems : [];
    if (nodes.settingsLibraries) {
      const libraries = settings && Array.isArray(settings.libraries) ? settings.libraries : [];
      const render = library => renderLibraryRow(library, systems);
      if (untouched('libraries')) nodes.settingsLibraries.replaceChildren(...libraries.map(render));
      else mergeSettingsRows(nodes.settingsLibraries, 'libraries', libraries, library => (library && library.id) || '', render);
    }
    if (nodes.settingsTargets) {
      const targets = settings && Array.isArray(settings.targets) ? settings.targets : [];
      if (untouched('targets')) {
        settingsSelectedTargetRow = null;
        nodes.settingsTargets.replaceChildren(...targets.map(renderTargetRow));
      } else {
        mergeSettingsRows(nodes.settingsTargets, 'targets', targets, target => (target && target.name) || '', renderTargetRow);
      }
    }
    // A merged target list can add names, so the picker always refreshes.
    // Keep an explicit selection (including a rename of that selected row);
    // otherwise use the server's selected target.
    const keepSelected = !untouched('selectedTarget');
    refreshSelectedTargetOptions(keepSelected
      ? nodes.settingsSelectedTarget && nodes.settingsSelectedTarget.value
      : settings && settings.selected_target);
    settingsSelectedTargetRow = targetSettingsRowByName(nodes.settingsSelectedTarget && nodes.settingsSelectedTarget.value);
    if (nodes.settingsHostHealth) {
      nodes.settingsHostHealth.textContent = nodes.health ? nodes.health.textContent : '';
    }
    if (nodes.settingsMessage) nodes.settingsMessage.textContent = '';
    if (!preserveTouched || settingsTouched.size === 0) settingsCleanGeneration = settingsGeneration;
    if (!preserveTouched) clearSettingsTouched();
  }

  function clearSettingsTouched() {
    settingsTouched.clear();
    [nodes.settingsLibraries, nodes.settingsTargets].forEach(container => {
      if (!container) return;
      Array.from(container.children).forEach(row => { row._fogcastTouched = false; });
    });
    settingsRemovedRows.libraries.clear();
    settingsRemovedRows.targets.clear();
  }

  async function openSettings() {
    closeGameActionsMenu({ restoreFocus: false });
    if (keyboardPane !== 'settings') settingsReturnPane = keyboardPane;
    if (nodes.settings) nodes.settings.hidden = false;
    if (nodes.saveSettings) nodes.saveSettings.disabled = true;
    setSettingsChromeInert(true);
    keyboardPane = 'settings';
    writePaneAttribute();
    bumpSettingsGeneration();
    clearSettingsTouched();
    const loadToken = ++settingsLoadToken;
    resetAttractTimer();
    try {
      await controller.loadSettings();
      if (loadToken !== settingsLoadToken || !settingsIsOpen()) return;
      fillSettingsForm(controller.getState().librarySettings, true);
      if (nodes.saveSettings) nodes.saveSettings.disabled = false;
    } catch (error) {
      if (loadToken !== settingsLoadToken || !settingsIsOpen()) return;
      if (nodes.saveSettings) nodes.saveSettings.disabled = true;
      if (nodes.settingsMessage) {
        nodes.settingsMessage.textContent = privacyMessage(error, 'Library settings could not be loaded.');
      }
    }
    if (loadToken !== settingsLoadToken || !settingsIsOpen()) return;
    forceKeyboardRestore = true;
    restoreKeyboardFocus();
  }

  function closeSettings() {
    settingsLoadToken += 1;
    bumpSettingsGeneration();
    if (nodes.settings) nodes.settings.hidden = true;
    setSettingsChromeInert(false);
    setKeyboardPane(settingsReturnPane || 'rail');
    resetAttractTimer();
  }

  function parseRegionsInput(value) {
    return String(value || '')
      .split(',')
      .map(item => item.trim())
      .filter(Boolean);
  }

  async function saveSettingsFromForm() {
    const generation = settingsGeneration;
    const idle = Number(nodes.settingsAttractIdle && nodes.settingsAttractIdle.value);
    const regions = parseRegionsInput(nodes.settingsPreferredRegions && nodes.settingsPreferredRegions.value);
    const libraries = nodes.settingsLibraries ? Array.from(nodes.settingsLibraries.children).map(row => ({
      id: row.getAttribute('data-library-id') || '',
      system: row._fogcastFields.system.value,
      root: row._fogcastFields.root.value,
    })) : [];
    const targets = nodes.settingsTargets ? Array.from(nodes.settingsTargets.children).map(row => {
      const fields = row._fogcastFields;
      const target = { name: fields.name.value, address: fields.address.value, enabled: fields.enabled.checked === true };
      if (row._fogcastOriginalName && row._fogcastOriginalName !== fields.name.value) {
        target.original_name = row._fogcastOriginalName;
      }
      if (row._fogcastAgentDirty) target.agent = row._fogcastAgentClear ? '' : fields.agent.value;
      return target;
    }) : [];
    try {
      await controller.saveSettings({
        attract_idle_seconds: idle,
        preferred_regions: regions,
        video_profile: nodes.settingsVideoProfile ? nodes.settingsVideoProfile.value : 'direct',
        libraries,
        targets,
        selected_target: nodes.settingsSelectedTarget ? nodes.settingsSelectedTarget.value : '',
      });
      if (settingsRequestExpired(generation)) return;
      fillSettingsForm(controller.getState().librarySettings);
    } catch (error) {
      if (settingsRequestExpired(generation)) return;
      if (nodes.settingsMessage) {
        nodes.settingsMessage.textContent = privacyMessage(error, 'Library settings could not be saved.');
      }
    }
  }

  function typingTarget(target) {
    if (!target) return false;
    if (nodes.search && target === nodes.search) return true;
    const tag = String(target.tagName || '').toUpperCase();
    return tag === 'INPUT' || tag === 'TEXTAREA' || tag === 'SELECT';
  }

  function isSearchInput(target) {
    return Boolean(target && (target === nodes.search || target.id === 'game-search'));
  }

  function isLaunchTarget(target) {
    return Boolean(target && target.id === 'launch-game');
  }

  function isCollectionEditor(target) {
    return Boolean(target && (
      target.id === 'create-collection'
      || target.id === 'save-collection'
      || target.id === 'rename-collection'
      || target.id === 'delete-collection'
      || target.id === 'collection-name'
    ));
  }

  function isLayoutToggle(target) {
    return Boolean(target && (
      target === nodes.layoutCover
      || target === nodes.layoutList
      || target.id === 'layout-cover'
      || target.id === 'layout-list'
    ));
  }

  function isCoverWallTarget(target) {
    if (!target) return false;
    if (String(target.className || '').includes('game-card')) return true;
    return Boolean(nodes.list && (target === nodes.list || target.parentNode === nodes.list));
  }

  function visibleGames() {
    return state.gameViews || [];
  }

  function nodeIsConnected(node) {
    if (!node) return false;
    if (typeof node.isConnected === 'boolean') return node.isConnected;
    let current = node;
    const seen = new Set();
    while (current && !seen.has(current)) {
      seen.add(current);
      if (current.id && typeof document.getElementById === 'function' && document.getElementById(current.id) === current) {
        return true;
      }
      current = current.parentNode;
    }
    return false;
  }

  function writePaneAttribute() {
    const launcher = typeof document.getElementById === 'function' ? document.getElementById('launcher') : null;
    if (launcher && typeof launcher.setAttribute === 'function') {
      launcher.setAttribute('data-keyboard-pane', keyboardPane);
    }
  }

  function railItems() {
    const items = [
      nodes.navHome,
      nodes.navAll,
      nodes.navContinue,
      nodes.navFavorites,
      nodes.navRecents,
      nodes.navUnplayed,
      nodes.navRecentlyAdded,
    ].filter(Boolean);
    const collections = nodes.collectionList && nodes.collectionList.children ? Array.from(nodes.collectionList.children) : [];
    collections.forEach(item => {
      if (item && String(item.className || '').includes('nav-item')) items.push(item);
    });
    const platforms = nodes.platformList && nodes.platformList.children ? Array.from(nodes.platformList.children) : [];
    platforms.forEach(item => {
      if (item && String(item.className || '').includes('nav-item')) items.push(item);
    });
    return items;
  }

  function collectClassNodes(root, className, found) {
    if (!root) return found;
    if (String(root.className || '').includes(className)) found.push(root);
    const children = root.children ? Array.from(root.children) : [];
    children.forEach(child => collectClassNodes(child, className, found));
    return found;
  }

  function gameCardNodes() {
    if (nodes.list && typeof nodes.list.querySelectorAll === 'function') {
      try {
        return Array.from(nodes.list.querySelectorAll('.game-card'));
      } catch (_) {
        /* fall through to a descendant walk */
      }
    }
    return collectClassNodes(nodes.list, 'game-card', []).filter(node => node !== nodes.list);
  }

  function homeRailTracks() {
    if (nodes.list && typeof nodes.list.querySelectorAll === 'function') {
      try {
        return Array.from(nodes.list.querySelectorAll('.home-rail-track'));
      } catch (_) {
        /* fall through to a descendant walk */
      }
    }
    return collectClassNodes(nodes.list, 'home-rail-track', []).filter(node => node !== nodes.list);
  }

  function cardsInTrack(track) {
    if (!track) return [];
    if (typeof track.querySelectorAll === 'function') {
      try {
        return Array.from(track.querySelectorAll('.game-card'));
      } catch (_) {
        /* fall through */
      }
    }
    const children = track.children ? Array.from(track.children) : [];
    return children.filter(child => String(child.className || '').includes('game-card'));
  }

  function detailLaunchButton() {
    const byId = typeof document.getElementById === 'function' ? document.getElementById('launch-game') : null;
    if (byId) return byId;
    const children = nodes.launchActions && nodes.launchActions.children ? Array.from(nodes.launchActions.children) : [];
    return children.find(child => child.id === 'launch-game') || null;
  }

  function selectedRailItem() {
    const items = railItems();
    return items.find(item => String(item.className || '').includes('selected')) || items[0] || null;
  }

  function selectedHomeCardNode() {
    const tracks = homeRailTracks();
    if (!tracks.length) return null;
    const rail = Math.max(0, Math.min(tracks.length - 1, Number(homeFocus.rail) || 0));
    const cards = cardsInTrack(tracks[rail]);
    if (!cards.length) return null;
    const card = Math.max(0, Math.min(cards.length - 1, Number(homeFocus.card) || 0));
    return cards[card] || null;
  }

  function selectedCardNode() {
    if (keyboardPane === 'home' || (isHomeView() && keyboardPane !== 'grid')) {
      return selectedHomeCardNode() || null;
    }
    const cards = gameCardNodes();
    return cards.find(card => String(card.className || '').includes('selected') || card.getAttribute('aria-pressed') === 'true')
      || cards[0]
      || null;
  }

  function syncPaneFromTarget(target) {
    if (!target) return;
    if (settingsIsOpen() || isSettingsTarget(target)) {
      keyboardPane = 'settings';
    } else if (nodes.search && (target === nodes.search || target.id === 'game-search')) {
      keyboardPane = 'search';
    } else if (railItems().includes(target) || (nodes.platformList && target.parentNode === nodes.platformList)) {
      keyboardPane = 'rail';
    } else if (String(target.className || '').includes('game-card') || (nodes.list && target.parentNode === nodes.list)) {
      keyboardPane = catalogPane();
    } else if (target.id === 'launch-game' || target.id === 'favorite-game' || target.id === 'game-version'
      || (nodes.detail && (target === nodes.detail || target.parentNode === nodes.detail
        || target.parentNode === nodes.detailContent || target.parentNode === nodes.launchActions))) {
      keyboardPane = 'detail';
    }
    writePaneAttribute();
  }

  function restoreKeyboardFocus() {
    if (coreLibraryIsOpen()) return;
    if (attractActive) return;
    if (gameActionsMenuIsOpen()) {
      const activeMenu = typeof document !== 'undefined' ? document.activeElement : null;
      if (activeMenu && isGameActionsMenuTarget(activeMenu) && nodeIsConnected(activeMenu)) {
        writePaneAttribute();
        return;
      }
      const first = gameActionsMenuItems()[0];
      if (first) {
        focusGameActionsItem(first);
        writePaneAttribute();
        return;
      }
    }
    const active = typeof document !== 'undefined' ? document.activeElement : null;
    if (settingsIsOpen() || keyboardPane === 'settings') {
      keyboardPane = 'settings';
      if (!forceKeyboardRestore && active && nodeIsConnected(active) && isSettingsTarget(active)) {
        writePaneAttribute();
        return;
      }
      forceKeyboardRestore = false;
      focusWithoutScroll(nodes.settingsAttractIdle || nodes.openSettings);
      writePaneAttribute();
      return;
    }
    if (!forceKeyboardRestore && active && nodeIsConnected(active)) {
      syncPaneFromTarget(active);
      writePaneAttribute();
      return;
    }
    forceKeyboardRestore = false;
    if (keyboardPane === 'search') {
      focusWithoutScroll(nodes.search);
    } else if (keyboardPane === 'rail') {
      focusWithoutScroll(selectedRailItem());
    } else if (keyboardPane === 'detail') {
      focusWithoutScroll(detailLaunchButton() || nodes.detail);
    } else if (keyboardPane === 'home') {
      const card = selectedCardNode() || nodes.list;
      focusWithoutScroll(card);
      scrollHomeCardIntoView(card);
    } else {
      keyboardPane = 'grid';
      const card = selectedCardNode() || nodes.list;
      focusWithoutScroll(card);
      if (isListLayout()) scrollHomeCardIntoView(card);
    }
    writePaneAttribute();
  }

  function setKeyboardPane(pane) {
    keyboardPane = pane;
    forceKeyboardRestore = true;
    writePaneAttribute();
    restoreKeyboardFocus();
  }

  function notifySearchInput() {
    if (!nodes.search) return;
    if (typeof Event === 'function' && typeof nodes.search.dispatchEvent === 'function') {
      try {
        nodes.search.dispatchEvent(new Event('input', { bubbles: true }));
        return;
      } catch (_) {
        /* fall through to stored listener */
      }
    }
    const listener = nodes.search.listeners && typeof nodes.search.listeners.get === 'function'
      ? nodes.search.listeners.get('input')
      : null;
    if (typeof listener === 'function') listener({ target: nodes.search });
  }

  function typeToSearch(key) {
    if (!nodes.search) return;
    keyboardPane = 'search';
    if (key && key !== '/') nodes.search.value = String(key);
    forceKeyboardRestore = true;
    focusWithoutScroll(nodes.search);
    writePaneAttribute();
    if (key && key !== '/') notifySearchInput();
  }

  function isTypeToSearchKey(event) {
    if (!event || event.ctrlKey || event.metaKey || event.altKey) return false;
    const key = event.key;
    if (key === '/') return true;
    if (!key || key.length !== 1 || key === ' ') return false;
    return key !== '\u0000' && !/[\u0000-\u001f]/.test(key);
  }

  function focusedRailIndex() {
    const items = railItems();
    const active = typeof document !== 'undefined' ? document.activeElement : null;
    const fromFocus = items.findIndex(item => item === active);
    if (fromFocus >= 0) return fromFocus;
    const fromSelected = items.findIndex(item => String(item.className || '').includes('selected'));
    return fromSelected >= 0 ? fromSelected : 0;
  }

  function moveRail(delta) {
    const items = railItems();
    if (!items.length) return;
    const current = focusedRailIndex();
    const next = Math.max(0, Math.min(items.length - 1, current + delta));
    keyboardPane = 'rail';
    forceKeyboardRestore = true;
    focusWithoutScroll(items[next]);
    writePaneAttribute();
  }

  async function commitRail(item) {
    const target = item || railItems()[focusedRailIndex()] || selectedRailItem();
    if (target && typeof target.click === 'function') await target.click();
    if (isHomeView()) {
      keyboardPane = 'home';
      writePaneAttribute();
      if (!homeRailTracks().length) {
        forceKeyboardRestore = true;
        restoreKeyboardFocus();
        return;
      }
      return focusHomeCard(homeFocus.rail, homeFocus.card);
    }
    keyboardPane = 'grid';
    forceKeyboardRestore = true;
    writePaneAttribute();
    if (!state.selectedLiveGame && visibleGames().length) {
      await controller.selectGame(visibleGames()[0].live.id);
      return;
    }
    restoreKeyboardFocus();
  }

  function focusedHomePosition() {
    const tracks = homeRailTracks();
    const active = typeof document !== 'undefined' ? document.activeElement : null;
    for (let rail = 0; rail < tracks.length; rail += 1) {
      const cards = cardsInTrack(tracks[rail]);
      const card = cards.findIndex(node => node === active);
      if (card >= 0) return { rail, card, tracks, cards };
    }
    const storedRail = Math.max(0, Math.min(Math.max(0, tracks.length - 1), Number(homeFocus.rail) || 0));
    const storedCards = tracks.length ? cardsInTrack(tracks[storedRail]) : [];
    if (storedCards.length) {
      const storedCard = Math.max(0, Math.min(storedCards.length - 1, Number(homeFocus.card) || 0));
      return { rail: storedRail, card: storedCard, tracks, cards: storedCards };
    }
    const firstCards = tracks.length ? cardsInTrack(tracks[0]) : [];
    return { rail: 0, card: 0, tracks, cards: firstCards };
  }

  async function focusHomeCard(rail, card) {
    const tracks = homeRailTracks();
    if (!tracks.length) return;
    const nextRail = Math.max(0, Math.min(tracks.length - 1, rail));
    const cards = cardsInTrack(tracks[nextRail]);
    if (!cards.length) return;
    const nextCard = Math.max(0, Math.min(cards.length - 1, card));
    homeFocus = { rail: nextRail, card: nextCard };
    keyboardPane = 'home';
    forceKeyboardRestore = true;
    const node = cards[nextCard];
    const id = node && typeof node.getAttribute === 'function' ? node.getAttribute('data-game-id') : '';
    if (id) await controller.selectGame(id);
    const focused = selectedHomeCardNode() || node;
    focusWithoutScroll(focused);
    scrollHomeCardIntoView(focused);
    writePaneAttribute();
  }

  async function moveHome(dRail, dCard, edge) {
    const position = focusedHomePosition();
    if (!position.tracks.length) return;
    if (edge === 'start') return focusHomeCard(position.rail, 0);
    if (edge === 'end') {
      const cards = cardsInTrack(position.tracks[position.rail]);
      return focusHomeCard(position.rail, Math.max(0, cards.length - 1));
    }
    return focusHomeCard(position.rail + dRail, position.card + dCard);
  }

  function enterDetail() {
    const visible = visibleGames();
    keyboardPane = 'detail';
    forceKeyboardRestore = true;
    writePaneAttribute();
    if (!state.selectedLiveGame && visible.length) {
      controller.selectGame(visible[0].live.id);
      return;
    }
    restoreKeyboardFocus();
  }

  async function ensureMoreCatalog(index) {
    if (!state.nextCursor) return;
    const visible = visibleGames();
    const cols = catalogColumns();
    if (index < visible.length - Math.max(1, cols)) return;
    await controller.loadMoreCatalog();
  }

  async function moveWall(delta) {
    const visible = visibleGames();
    if (!visible.length) {
      if (state.nextCursor) await controller.loadMoreCatalog();
      return;
    }
    const current = visible.findIndex(item => isSelectedGame(state.selectedLiveGame, item.live));
    const next = current < 0 ? 0 : Math.max(0, Math.min(visible.length - 1, current + delta));
    keyboardPane = 'grid';
    forceKeyboardRestore = true;
    await controller.selectGame(visible[next].live.id);
    await ensureMoreCatalog(next);
  }

  async function jumpWall(edge) {
    keyboardPane = 'grid';
    forceKeyboardRestore = true;
    if (edge === 'end' && state.nextCursor) await controller.loadMoreCatalog();
    const visible = visibleGames();
    if (!visible.length) return;
    const index = edge === 'end' ? visible.length - 1 : 0;
    await controller.selectGame(visible[index].live.id);
    if (edge === 'end') await ensureMoreCatalog(index);
  }

  function moveGrid(key) {
    const cols = catalogColumns();
    const visible = visibleGames();
    const current = visible.findIndex(item => isSelectedGame(state.selectedLiveGame, item.live));
    if (key === 'ArrowLeft' && (current <= 0 || current % cols === 0)) {
      setKeyboardPane('rail');
      return;
    }
    if (key === 'ArrowRight') {
      if (isListLayout()) return;
      return moveWall(1);
    }
    if (key === 'ArrowLeft') return moveWall(-1);
    if (key === 'ArrowDown') return moveWall(cols);
    if (key === 'ArrowUp') return moveWall(current >= 0 && current < cols ? -current : -cols);
  }

  controller = createAppController({
    metadataAdapter: root.FogCastMetadata,
    onStateChange: handleStateChange,
    uiStamps: true,
  });
  state = controller.getState();
  nodes.refresh.addEventListener('click', loadCatalog);
  nodes.search.addEventListener('input', () => {
    if (searchTimer) root.clearTimeout(searchTimer);
    searchTimer = root.setTimeout(searchFromInput, 180);
  });
  if (nodes.systemFilter) nodes.systemFilter.addEventListener('change', () => controller.setCatalogFilter('system', nodes.systemFilter.value));
  if (nodes.regionFilter) nodes.regionFilter.addEventListener('change', () => controller.setCatalogFilter('region', nodes.regionFilter.value));
  if (nodes.genreFilter) nodes.genreFilter.addEventListener('change', () => controller.setCatalogFilter('genre', nodes.genreFilter.value));
  if (nodes.yearFilter) nodes.yearFilter.addEventListener('change', () => controller.setCatalogFilter('year', nodes.yearFilter.value));
  if (nodes.sortFilter) {
    nodes.sortFilter.addEventListener('change', () => {
      if (nodes.sortFilter.disabled) return;
      return controller.setCatalogSort(nodes.sortFilter.value);
    });
  }
  if (nodes.hidePrerelease) nodes.hidePrerelease.addEventListener('change', () => controller.setCatalogFilter('hide_prerelease', nodes.hidePrerelease.checked));
  if (nodes.hideHacks) nodes.hideHacks.addEventListener('change', () => controller.setCatalogFilter('hide_hacks', nodes.hideHacks.checked));
  if (nodes.availabilityFilter) nodes.availabilityFilter.addEventListener('change', () => controller.setCatalogFilter('availability', nodes.availabilityFilter.value));
  if (nodes.navHome) nodes.navHome.addEventListener('click', () => { keyboardPane = 'rail'; return navigateLibrary(() => controller.openHome()); });
  if (nodes.navAll) nodes.navAll.addEventListener('click', () => { keyboardPane = 'rail'; return navigateLibrary(() => controller.setLibraryNav('', ''), true); });
  if (nodes.navContinue) nodes.navContinue.addEventListener('click', () => { keyboardPane = 'rail'; return navigateLibrary(() => controller.setLibraryNav('continue', ''), true); });
  if (nodes.navFavorites) nodes.navFavorites.addEventListener('click', () => { keyboardPane = 'rail'; return navigateLibrary(() => controller.setLibraryNav('favorites', ''), true); });
  if (nodes.navRecents) nodes.navRecents.addEventListener('click', () => { keyboardPane = 'rail'; return navigateLibrary(() => controller.setLibraryNav('recents', ''), true); });
  if (nodes.navUnplayed) nodes.navUnplayed.addEventListener('click', () => { keyboardPane = 'rail'; return navigateLibrary(() => controller.setLibraryNav('unplayed', ''), true); });
  if (nodes.navRecentlyAdded) nodes.navRecentlyAdded.addEventListener('click', () => { keyboardPane = 'rail'; return navigateLibrary(() => controller.setLibraryNav('recently_added', ''), true); });
  if (nodes.layoutCover) nodes.layoutCover.addEventListener('click', () => controller.setCatalogLayout('cover'));
  if (nodes.layoutList) nodes.layoutList.addEventListener('click', () => controller.setCatalogLayout('list'));
  if (nodes.createCollection) nodes.createCollection.addEventListener('click', () => beginCollectionEditor('create'));
  if (nodes.renameCollection) nodes.renameCollection.addEventListener('click', () => beginCollectionEditor('rename'));
  if (nodes.saveCollection) nodes.saveCollection.addEventListener('click', () => { void saveCollectionEditor(); });
  if (nodes.deleteCollection) nodes.deleteCollection.addEventListener('click', () => { void controller.deleteCollection(state.collection); });
  if (nodes.openSettings) nodes.openSettings.addEventListener('click', () => { void openSettings(); });
  if (nodes.closeSettings) nodes.closeSettings.addEventListener('click', closeSettings);
  if (nodes.saveSettings) nodes.saveSettings.addEventListener('click', () => { void saveSettingsFromForm(); });
  if (nodes.addLibrary) nodes.addLibrary.addEventListener('click', addLibrarySettingsRow);
  if (nodes.addTarget) nodes.addTarget.addEventListener('click', addTargetSettingsRow);
  if (nodes.settingsSelectedTarget) nodes.settingsSelectedTarget.addEventListener('change', () => {
    settingsSelectedTargetRow = targetSettingsRowByName(nodes.settingsSelectedTarget.value);
    touchSettings('selectedTarget');
  });
  if (nodes.settingsAttractIdle) nodes.settingsAttractIdle.addEventListener('input', () => touchSettings('attract'));
  if (nodes.settingsPreferredRegions) nodes.settingsPreferredRegions.addEventListener('input', () => touchSettings('regions'));
  if (nodes.settingsVideoProfile) nodes.settingsVideoProfile.addEventListener('change', () => touchSettings('video'));
  if (typeof document.addEventListener === 'function') {
    document.addEventListener('pointerlockchange', () => { if (!mouseCaptured()) { capturedMouseButtons=0; void controller.sendMouseRelative(0,0,0); } renderSession(); });
    document.addEventListener('mousemove', event => {
      if (!mouseCaptured()) return;
      const dx=Math.max(-32768,Math.min(32767,Math.trunc(event.movementX || 0)));
      const dy=Math.max(-32768,Math.min(32767,Math.trunc(event.movementY || 0)));
      if (dx || dy) void controller.sendMouseRelative(dx,dy,capturedMouseButtons);
    });
    for (const type of ['mousedown','mouseup']) document.addEventListener(type,event => {
      if (!mouseCaptured()) return;
      event.preventDefault?.(); event.stopPropagation?.();
      if (event.button !== 0 && event.button !== 2) return;
      const bit=event.button===0 ? 1 : 2;
      if (type==='mousedown') capturedMouseButtons |= bit; else capturedMouseButtons &= ~bit;
      void controller.sendMouseRelative(0,0,capturedMouseButtons);
    });
    document.addEventListener('contextmenu',event => { if(mouseCaptured()) event.preventDefault?.(); });
    document.addEventListener('keyup', event => {
      if (keyboardCapture.active) forwardCapturedKey(event, false);
    });
    if (typeof window !== 'undefined' && typeof window.addEventListener === 'function') {
      // Key releases are lost while the page is unfocused; release held keys.
      window.addEventListener('blur', () => { releaseCapturedKeys(); releaseCapturedMouse(); });
    }
    document.addEventListener('keydown', event => {
      if (keyboardCapture.active) {
        forwardCapturedKey(event, true);
        return;
      }
      if (coreLibraryIsOpen()) return;
      if (attractActive) {
        event.preventDefault?.();
        exitAttract();
        return;
      }
      if (gameActionsMenuIsOpen()) {
        if (event.key === 'Escape') {
          event.preventDefault?.();
          closeGameActionsMenu({ restoreFocus: true });
          return;
        }
        if (event.key === 'ArrowDown' || event.key === 'ArrowUp' || event.key === 'Home' || event.key === 'End') {
          event.preventDefault?.();
          if (event.key === 'Home') return moveGameActionsMenu(0, 'start');
          if (event.key === 'End') return moveGameActionsMenu(0, 'end');
          return moveGameActionsMenu(event.key === 'ArrowDown' ? 1 : -1);
        }
        if (event.key === 'Enter') {
          event.preventDefault?.();
          const items = gameActionsMenuItems();
          const active = typeof document !== 'undefined' ? document.activeElement : null;
          const item = items.includes(active) ? active : items[0];
          if (item && typeof item.click === 'function') return item.click();
          return;
        }
        if (isGameActionsMenuOpenKey(event)) {
          event.preventDefault?.();
          openGameActionsMenuFromEvent(event);
          return;
        }
        if (isTypeToSearchKey(event)) {
          closeGameActionsMenu({ restoreFocus: false });
        } else {
          return;
        }
      }
      if (settingsIsOpen()) {
        if (event.key === 'Escape') {
          event.preventDefault?.();
          closeSettings();
          return;
        }
        if (event.key === 'Tab') {
          wrapSettingsFocus(event);
          return;
        }
        if (typingTarget(event.target) && isSettingsTarget(event.target)) return;
        if (!isSettingsTarget(event.target)) {
          event.preventDefault?.();
          forceKeyboardRestore = true;
          restoreKeyboardFocus();
          return;
        }
        return;
      }
      if (typingTarget(event.target)) {
        if (isSearchInput(event.target)) {
          if (event.key === 'Escape') {
            event.preventDefault?.();
            if (nodes.search) nodes.search.blur?.();
            setKeyboardPane(state.selectedLiveGame ? catalogPane() : 'rail');
          } else if (event.key === 'ArrowDown' || event.key === 'Enter') {
            event.preventDefault?.();
            setKeyboardPane(catalogPane());
            if (!state.selectedLiveGame && visibleGames().length) {
              void controller.selectGame(visibleGames()[0].live.id);
            }
          }
        } else if (event.target && event.target.id === 'collection-name') {
          if (event.key === 'Escape') {
            event.preventDefault?.();
            cancelCollectionEditor();
          } else if (event.key === 'Enter') {
            event.preventDefault?.();
            void saveCollectionEditor();
          }
        }
        return;
      }
      if (isTypeToSearchKey(event)) {
        event.preventDefault?.();
        typeToSearch(event.key);
        return;
      }
      if (isGameActionsMenuOpenKey(event)) {
        const opened = openGameActionsMenuFromEvent(event);
        if (opened) {
          event.preventDefault?.();
          return;
        }
      }
      if (isCollectionEditor(event.target) || isLayoutToggle(event.target)) return;
      syncPaneFromTarget(event.target);
      if (event.key === 'Escape') {
        event.preventDefault?.();
        if (keyboardPane === 'detail') setKeyboardPane(catalogPane());
        else if (keyboardPane === 'grid' || keyboardPane === 'home') setKeyboardPane('rail');
        else if (keyboardPane === 'search') setKeyboardPane(state.selectedLiveGame ? catalogPane() : 'rail');
        return;
      }
      if (event.key === 'Enter') {
        if (keyboardPane === 'rail') {
          event.preventDefault?.();
          return commitRail();
        }
        if ((keyboardPane === 'grid' || keyboardPane === 'home') && isCoverWallTarget(event.target)) {
          event.preventDefault?.();
          return enterDetail();
        }
        if (keyboardPane === 'detail' && isLaunchTarget(event.target)) {
          event.preventDefault?.();
          return launchSelected();
        }
        if (keyboardPane === 'search' && isSearchInput(event.target)) {
          event.preventDefault?.();
          setKeyboardPane(catalogPane());
        }
        return;
      }
      if (event.key === 'Home' || event.key === 'End') {
        event.preventDefault?.();
        if (keyboardPane === 'rail') {
          const items = railItems();
          if (!items.length) return;
          keyboardPane = 'rail';
          forceKeyboardRestore = true;
          focusWithoutScroll(event.key === 'Home' ? items[0] : items[items.length - 1]);
          writePaneAttribute();
          return;
        }
        if (keyboardPane === 'home') {
          return moveHome(0, 0, event.key === 'Home' ? 'start' : 'end');
        }
        return jumpWall(event.key === 'Home' ? 'start' : 'end');
      }
      if (event.key === 'ArrowRight' || event.key === 'ArrowLeft' || event.key === 'ArrowDown' || event.key === 'ArrowUp') {
        event.preventDefault?.();
        if (keyboardPane === 'rail') {
          if (event.key === 'ArrowRight') return commitRail();
          if (event.key === 'ArrowDown') moveRail(1);
          else if (event.key === 'ArrowUp') moveRail(-1);
          return;
        }
        if (keyboardPane === 'detail') {
          if (event.key === 'ArrowLeft') setKeyboardPane(catalogPane());
          return;
        }
        if (keyboardPane === 'home' || (isHomeView() && keyboardPane !== 'grid')) {
          keyboardPane = 'home';
          if (event.key === 'ArrowRight') return moveHome(0, 1);
          if (event.key === 'ArrowLeft') return moveHome(0, -1);
          if (event.key === 'ArrowDown') return moveHome(1, 0);
          if (event.key === 'ArrowUp') return moveHome(-1, 0);
          return;
        }
        if (keyboardPane !== 'grid') setKeyboardPane('grid');
        return moveGrid(event.key);
      }
    });
    document.addEventListener('pointerdown', event => {
      if (gameActionsMenuIsOpen() && !isGameActionsMenuTarget(event && event.target)) {
        closeGameActionsMenu({ restoreFocus: false });
      }
      exitAttract();
    });
    if (!(Number(root.FogCastAttractIdleMs) > 0)) {
      document.addEventListener('mousemove', resetAttractTimer);
    }
    document.addEventListener('focusin', event => {
      if (coreLibraryIsOpen()) return;
      if (gameActionsMenuIsOpen() && event && event.target && !isGameActionsMenuTarget(event.target)) {
        closeGameActionsMenu({ restoreFocus: false });
      }
      if (settingsIsOpen()) {
        if (event && event.target && !isSettingsTarget(event.target)) {
          forceKeyboardRestore = true;
          restoreKeyboardFocus();
        }
        resetAttractTimer();
        return;
      }
      if (attractActive) exitAttract();
      else resetAttractTimer();
      syncPaneFromTarget(event && event.target);
    });
  }
  if (nodes.attract) {
    nodes.attract.hidden = true;
    nodes.attract.addEventListener('click', exitAttract);
  }
  if (nodes.settings) nodes.settings.hidden = true;
  if (root.FogCastStorage) root.FogCastStorage.mount(document,root.fetch.bind(root));
  if (root.FogCastCoreLibrary) {
    root.FogCastCoreLibrary.mount(document, root.FogCastCoreLibrary.createController({
      fetchImpl: root.fetch.bind(root),
      onChange: state => { if (state.open) { hideAttract(); closeGameActionsMenu({ restoreFocus: false }); } },
      onCatalogChange: () => { nodes.refresh?.click(); }
    }));
  }
  if (nodes.gameActions) nodes.gameActions.hidden = true;
  renderCatalog();
  renderLibraryNav();
  renderDetail(null);
  renderSession();
  writePaneAttribute();
  void loadSession();
  if (root.FogCastConnectionPollingEnabled === true) {
    void controller.refreshConnection();
    root.setInterval?.(() => { void controller.refreshConnection(); }, 2000);
  }
  void controller.openHome();
  void controller.loadPlatforms();
  void hydrateAttractIdle();
})(globalThis);
