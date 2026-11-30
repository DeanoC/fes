'use strict';

(function installFogCastAppController(root) {
  const model = root.FogCastAppModel
    || (typeof require === 'function' ? require('./ui_app_model.js') : null);
  const {
    gamesPath,
    gameDetailPath,
    HOME_RAIL_LIMIT,
    HOME_CUSTOM_RAIL_CAP,
    HOME_SMART_RAILS,
    collectionFetchSort,
    catalogEffectiveSort,
    HOME_LAUNCH_RECONCILE_RAILS,
    MAX_ATTRACT_IDLE_SECONDS,
    uniqueCollectionID,
    parseCollection,
    parseCollectionList,
    presentationPath,
    clientStamp,
    launchRequest,
    presentationIdentity,
    samePresentationIdentity,
    createError,
    errorSnapshot,
    parseConnection,
    systemLabel,
    titlesPath,
    editionPreferencesPath,
    parseLibraryTitles,
    titleOptionList,
    choiceGameRows,
    findGameRow,
    viableTitleOptions,
    titleForPreference,
    titleForGame,
    canonicalEditionQuery,
    resolvePlay,
    playChoiceFor,
    findLiveGameInState,
    groupedWallNeedsSessionHydration,
    launchBlockReason,
    parseCatalog,
    parseDetail,
    parseSession,
    mouseEventRequest,
    sessionViewState,
    sessionRequest,
    stopRequest,
    uiEventRequest,
    attachInputRequest,
    detachInputRequest,
    keyboardHIDEventRequest,
    validateLaunchSuccess,
    validateStopSuccess,
    validateInputMutationSuccess,
    request,
    privacyMessage,
    fallbackPresentation,
    optionalArtworkHandle,
    parsePresentation,
    launcherGame,
    overlayLiveCover,
  } = model;

  function createAppController(options = {}) {
    const fetchImpl = options.fetchImpl
      || (typeof root.fetch === 'function' ? root.fetch.bind(root) : null);
    const uiStampsEnabled = options.uiStamps === true;
    const metadataAdapter = options.metadataAdapter || root.FogCastMetadata;
    const presentationEnabled = options.presentationEnabled === true || root.FogCastPresentationEnabled === true;
    const prefetchVisibleCovers = options.prefetchVisibleCovers === true || root.FogCastPrefetchVisibleCovers === true;
    const notify = typeof options.onStateChange === 'function' ? options.onStateChange : null;
    const coverRequests = Object.create(null);
    const presentationByID = Object.create(null);
    let coverObserver = null;
    const state = {
      query: '',
      collection: '',
      platformQuery: '',
      libraryView: 'home',
      catalogLayout: 'cover',
      homeRails: [],
      homeRailFailures: 0,
      nextCursor: '',
      loadingMore: false,
      platforms: [],
      collections: [],
      attractIdleSeconds: 60,
      librarySettings: null,
      games: [],
      gameViews: [],
      filters: Object.freeze({
        system: '', region: '', genre: '', year: '', availability: '',
        hide_prerelease: false, hide_hacks: false,
      }),
      facets: Object.freeze({ genres: [], years: [] }),
      sort: 'title',
      selectedLiveGame: null,
      selectedGameView: null,
      selectedPresentation: null,
      requestSequence: 0,
      settingsSequence: 0,
      collectionListSequence: 0,
      detailSequence: 0,
      presentationSequence: 0,
      selectionRevision: 0,
      statusSequence: 0,
      launchSequence: 0,
      stopSequence: 0,
      inputSequence: 0,
      sessionStarted: false,
      sessionAuthority: 'indeterminate',
      session: null,
      sessionPhase: 'idle',
      sessionError: null,
      sessionWarning: null,
      sessionMessage: '',
      sessionGameTitle: '',
      sessionLiveGame: null,
      flightId: '',
      activeMutation: null,
      mutationMessage: '',
      catalogState: 'loading',
      libraryTitles: [],
      playPicks: Object.freeze({}),
      playOptionError: '',
      playOriginPane: '',
      playContextLoaded: false,
      playOptionRows: [],
      playOptionState: 'loading',
      catalogError: null,
      metadataFallbackCount: 0,
      metadataState: presentationEnabled ? 'metadata_idle' : 'metadata_fallback',
      metadataError: null,
      launchState: 'idle',
      launchError: null,
      launchMessage: '',
      detailState: 'idle',
      detailError: null,
      hostState: 'unknown',
	  connection: null,
    };

    let retainedSessionTitleID = '';
    let retainedSessionTitle = '';
    let playContextGeneration = 0;
    let confirmedPicks = {};
    let localPlayPicks = {};
    // titleChoiceKeys holds the confirmed pick keys each title owns.
    const titleChoiceKeys = new Map();
    let playPickRevision = 0;
    const confirmedLocalKeys = new Set();
    const pendingPickRevisions = new Map();
    const pendingPickKeys = new Map();
    // pickEpoch advances when a pick starts or saves, so a preference GET can
    // tell that a title changed locally after the GET began.
    let pickEpoch = 0;
    const lastPickEpochs = new Map();
    const playPickSaves = new Map();

    function publishPlayPicks() {
      state.playPicks = Object.freeze({ ...confirmedPicks, ...localPlayPicks });
    }

    // A saved pick replaces every key the title owned before it.
    function confirmPlayPick(titleKey, pick) {
      for (const key of titleChoiceKeys.get(titleKey) || []) {
        if (Object.prototype.hasOwnProperty.call(pick, key)) continue;
        delete confirmedPicks[key];
        confirmedLocalKeys.delete(key);
      }
      confirmedPicks = { ...confirmedPicks, ...pick };
      Object.keys(pick).forEach(key => confirmedLocalKeys.add(key));
      titleChoiceKeys.set(titleKey, Object.keys(pick));
      lastPickEpochs.set(titleKey, ++pickEpoch);
    }

    function settlePendingPicks(titleKey) {
      for (const key of pendingPickKeys.get(titleKey) || []) delete localPlayPicks[key];
      pendingPickKeys.delete(titleKey);
      pendingPickRevisions.delete(titleKey);
    }

    function liveSessionTitle(id) {
      const selected = state.selectedLiveGame && state.selectedLiveGame.id === id
        ? state.selectedLiveGame
        : (state.selectedGameView && state.selectedGameView.live && state.selectedGameView.live.id === id
          ? state.selectedGameView.live
          : null);
      const game = state.games.find(candidate => candidate.id === id) || selected;
      return game && game.title ? game.title : '';
    }

    function retainActiveSessionTitle() {
      if (!state.session || state.session.state !== 'active' || !state.session.game_id) {
        retainedSessionTitleID = '';
        retainedSessionTitle = '';
        return;
      }
      const id = state.session.game_id;
      const title = liveSessionTitle(id);
      if (title) {
        retainedSessionTitleID = id;
        retainedSessionTitle = title;
        return;
      }
      if (retainedSessionTitleID !== id) {
        retainedSessionTitleID = id;
        retainedSessionTitle = '';
      }
    }

    function sessionTitle() {
      if (!state.session || state.session.state !== 'active' || !state.session.game_id) return '';
      const id = state.session.game_id;
      return liveSessionTitle(id) || (retainedSessionTitleID === id ? retainedSessionTitle : '');
    }

    function snapshot() {
      return {
        ...state,
        games: state.games.slice(),
        gameViews: state.gameViews.slice(),
        homeRails: (state.homeRails || []).slice(),
        selectedLiveGame: state.selectedLiveGame,
        selectedGameView: state.selectedGameView,
        sessionGameTitle: sessionTitle(),
      };
    }

    function emit() {
      retainActiveSessionTitle();
      const next = snapshot();
      if (notify) {
        try { notify(next); } catch (_) { /* rendering must not change request state */ }
      }
      return next;
    }

    function hasFetchedPresentation(id) {
      return Object.prototype.hasOwnProperty.call(presentationByID, id);
    }

    function presentationHasCover(presentation) {
      return Boolean(presentation && (
        presentation.coverArtworkHandle
        || presentation.backdropArtworkHandle
        || presentation.metadataState === 'ready'
      ));
    }

    function applyHomeRailPresentation(id, presentation) {
      if (!state.homeRails || !state.homeRails.length) return;
      state.homeRails = Object.freeze(state.homeRails.map(rail => {
        const views = rail.gameViews.map(view => (
          view.live.id === id ? Object.freeze({ live: view.live, presentation }) : view
        ));
        return Object.freeze({ ...rail, gameViews: Object.freeze(views) });
      }));
    }

    function applyCatalogPresentation(id, presentation) {
      presentationByID[id] = presentation;
      const index = state.games.findIndex(game => game.id === id);
      if (index < 0) return;
      const nextViews = state.gameViews.slice();
      nextViews[index] = Object.freeze({ live: state.games[index], presentation });
      state.gameViews = Object.freeze(nextViews);
      applyHomeRailPresentation(id, presentation);
      state.metadataFallbackCount = metadataFallbackCount(nextViews);
      if (state.selectedLiveGame && state.selectedLiveGame.id === id) {
        state.selectedPresentation = presentation;
        state.selectedGameView = nextViews[index];
        if (state.metadataState === 'metadata_idle' || state.metadataState === 'metadata_loading') {
          state.metadataState = presentation.metadataState;
        }
      }
    }

    function queueVisiblePresentation(id) {
      if (!prefetchVisibleCovers || !presentationEnabled || !id || coverRequests[id] || hasFetchedPresentation(id)) return;
      const index = state.games.findIndex(game => game.id === id);
      if (index < 0) return;
      const current = state.gameViews[index] && state.gameViews[index].presentation;
      if (presentationHasCover(current)) return;
      coverRequests[id] = true;
      request(fetchImpl, presentationPath(id)).then(payload => {
        const game = state.games.find(item => item.id === id);
        applyCatalogPresentation(id, parsePresentation(payload, game || { id }));
        if (!game) return;
        emit();
      }).catch(() => {
        if (!hasFetchedPresentation(id)) presentationByID[id] = fallbackPresentation();
      }).finally(() => {
        delete coverRequests[id];
      });
    }

    function observeVisibleCovers() {
      if (!prefetchVisibleCovers || !presentationEnabled) return;
      const Observer = options.IntersectionObserver || root.IntersectionObserver;
      let list = null;
      let cards = [];
      if (typeof document !== 'undefined' && document && typeof document.getElementById === 'function') {
        list = document.getElementById('catalog-list');
        if (list && typeof list.querySelectorAll === 'function') {
          cards = list.querySelectorAll('.game-card[data-game-id]');
        }
      }
      Array.prototype.forEach.call(cards, card => {
        const id = typeof card.getAttribute === 'function' ? card.getAttribute('data-game-id') : '';
        if (id) queueVisiblePresentation(id);
      });
      if (!cards.length) {
        if (state.catalogState !== 'loading') {
          state.games.forEach(game => queueVisiblePresentation(game.id));
        }
        return;
      }
      if (typeof Observer !== 'function') return;
      if (coverObserver) coverObserver.disconnect();
      coverObserver = new Observer(entries => {
        entries.forEach(entry => {
          if (!entry.isIntersecting) return;
          const id = entry.target.getAttribute('data-game-id');
          if (id) queueVisiblePresentation(id);
        });
      }, { root: list, rootMargin: '240px', threshold: 0.01 });
      Array.prototype.forEach.call(cards, card => {
        coverObserver.observe(card);
      });
    }

    function enrich(game) {
      return launcherGame(game, presentationEnabled ? null : metadataAdapter);
    }

    function retainPresentation(game, previous) {
      const next = enrich(game);
      const kept = presentationHasCover(previous) ? previous : presentationByID[game.id];
      if (!kept) return next;
      presentationByID[game.id] = overlayLiveCover(game, kept);
      return Object.freeze({ live: game, presentation: presentationByID[game.id] });
    }

    function metadataFallbackCount(views) {
      return views.reduce((count, view) => count + (view.presentation.isFallback ? 1 : 0), 0);
    }

    function resetSelectionState() {
      state.selectionRevision += 1;
      state.playOptionRows = [];
      state.playOptionState = 'loading';
      state.playOptionError = '';
      state.detailSequence += 1;
      state.presentationSequence += 1;
      state.selectedPresentation = null;
      state.metadataError = null;
      state.metadataState = presentationEnabled ? 'metadata_idle' : 'metadata_fallback';
      state.detailState = 'idle';
      state.detailError = null;
      if (!state.activeMutation) {
        state.launchState = 'idle';
        state.launchError = null;
        state.launchMessage = '';
      }
    }

    let sessionLiveSequence = 0;

    function reconcileSelection() {
      if (!state.selectedLiveGame) return;
      let index = state.games.findIndex(game => game.id === state.selectedLiveGame.id);
      if (index < 0 && state.selectedLiveGame.group_key) {
        index = state.games.findIndex(game => game.group_key === state.selectedLiveGame.group_key);
      }
      const wasMutating = Boolean(state.activeMutation);
      resetSelectionState();
      state.selectedLiveGame = index >= 0 ? state.games[index] : null;
      state.selectedGameView = index >= 0 ? state.gameViews[index] : null;
      if (wasMutating && !state.selectedLiveGame) state.selectedGameView = null;
    }

    function rememberFlight(session) {
      if (session && typeof session.flight_id === 'string' && session.flight_id) {
        state.flightId = session.flight_id;
      }
    }

    function postUIEvent(kind, detail) {
      if (!uiStampsEnabled || !fetchImpl) return;
      const spec = uiEventRequest(kind, detail, clientStamp(state.flightId));
      Promise.resolve(request(fetchImpl, spec.path, spec.options)).catch(() => {});
    }

    let lastFocusKey = '';
    let lastNavKey = '';

    function stampFocus(game) {
      const id = game && game.id ? String(game.id) : '';
      if (!id || id === lastFocusKey) return;
      lastFocusKey = id;
      postUIEvent('ui.focus', { game_id: id, title: game.title || '' });
    }

    function stampNav(reason, extra) {
      const key = [reason, state.libraryView || '', state.catalogLayout || '', state.collection || '', state.platformQuery || ''].join('|');
      if (key === lastNavKey) return;
      lastNavKey = key;
      const detail = Object.assign({
        reason: String(reason || ''),
        view: state.libraryView || '',
        layout: state.catalogLayout || '',
        collection: state.collection || '',
        platform: state.platformQuery || '',
      }, extra && typeof extra === 'object' ? extra : {});
      postUIEvent('ui.nav', detail);
    }

    function acceptSession(session) {
      rememberFlight(session);
      state.session = session;
      state.sessionAuthority = 'authoritative';
      state.sessionPhase = sessionViewState(session);
      state.sessionError = session.state === 'failed'
        ? { code: 'SESSION_FAILED', message: 'The local host reports a failed session.', status: 200 }
        : null;
      state.sessionWarning = null;
      state.sessionMessage = session.state === 'failed'
        ? 'The local host reports a failed session.'
        : '';
      if (session.state !== 'active' || !session.game_id) {
        sessionLiveSequence += 1;
        state.sessionLiveGame = null;
      } else if (state.sessionLiveGame && state.sessionLiveGame.id !== session.game_id) {
        state.sessionLiveGame = null;
      }
    }

    function sessionFailure(error, phase = 'unavailable') {
      state.sessionAuthority = state.session ? 'last-known' : 'indeterminate';
      state.sessionPhase = phase;
      const fallback = phase === 'malformed'
        ? 'The local host returned an invalid session response.'
        : 'The local host session could not be checked.';
      state.sessionError = errorSnapshot(error, fallback);
      if (phase === 'malformed') {
        state.sessionError.code = 'MALFORMED_RESPONSE';
        state.sessionError.message = fallback;
      }
      state.sessionWarning = phase === 'malformed' ? state.sessionError : null;
      state.sessionMessage = privacyMessage(error, state.sessionError.message);
      if (phase === 'malformed') state.sessionMessage = fallback;
    }

    async function emitHydratedSessionLive(isCurrent) {
      await hydrateSessionLiveGame();
      if (typeof isCurrent === 'function' && !isCurrent()) return snapshot();
      return emit();
    }

    async function hydrateSessionLiveGame() {
      const session = state.session;
      const sessionID = session && session.state === 'active' ? session.game_id : '';
      if (!sessionID) {
        state.sessionLiveGame = null;
        return;
      }
      const known = findLiveGameInState(state, sessionID);
      if (known) {
        state.sessionLiveGame = known;
        return;
      }
      if (!groupedWallNeedsSessionHydration(state, sessionID)) {
        state.sessionLiveGame = null;
        return;
      }
      const sequence = ++sessionLiveSequence;
      const requestedID = sessionID;
      let payload;
      try {
        payload = await request(fetchImpl, gameDetailPath(requestedID));
      } catch {
        if (sequence !== sessionLiveSequence) return;
        if (state.sessionLiveGame && state.sessionLiveGame.id !== requestedID) {
          state.sessionLiveGame = null;
        }
        return;
      }
      if (sequence !== sessionLiveSequence) return;
      if (!state.session || state.session.game_id !== requestedID || state.session.state !== 'active') {
        return;
      }
      try {
        state.sessionLiveGame = parseDetail(payload, requestedID);
      } catch {
        if (sequence !== sessionLiveSequence) return;
        if (state.sessionLiveGame && state.sessionLiveGame.id !== requestedID) {
          state.sessionLiveGame = null;
        }
      }
    }

    function mutationIsCurrent(mutation) {
      if (state.activeMutation !== mutation.kind) return false;
      if (mutation.kind === 'launch') return state.launchSequence === mutation.sequence;
      if (mutation.kind === 'stop') return state.stopSequence === mutation.sequence;
      if (mutation.kind === 'attach' || mutation.kind === 'detach') {
        return state.inputSequence === mutation.sequence;
      }
      return false;
    }

    async function loadSession() {
      if (state.activeMutation) {
        state.mutationMessage = 'A session transition is already in progress.';
        return emit();
      }
      const sequence = ++state.statusSequence;
      state.sessionStarted = true;
      state.sessionAuthority = 'indeterminate';
      state.sessionPhase = 'loading';
      state.sessionError = null;
      state.sessionWarning = null;
      state.sessionMessage = '';
      emit();
      try {
        const spec = sessionRequest();
        const payload = await request(fetchImpl, spec.path, spec.options);
        if (sequence !== state.statusSequence || state.activeMutation) return snapshot();
        acceptSession(parseSession(payload));
        emit();
        return emitHydratedSessionLive(
          () => sequence === state.statusSequence && !state.activeMutation
        );
      } catch (error) {
        if (sequence !== state.statusSequence || state.activeMutation) return snapshot();
        sessionFailure(error, error && error.code === 'MALFORMED_RESPONSE' ? 'malformed' : 'unavailable');
        return emit();
      }
    }

    async function reconcileMutation(mutation) {
      const sequence = ++state.statusSequence;
      try {
        const spec = sessionRequest();
        const payload = await request(fetchImpl, spec.path, spec.options);
        const session = parseSession(payload);
        if (sequence !== state.statusSequence || !mutationIsCurrent(mutation)) return { stale: true };
        acceptSession(session);
        void emitHydratedSessionLive(
          () => sequence === state.statusSequence && !state.activeMutation
        );
        return { session };
      } catch (error) {
        if (sequence !== state.statusSequence || !mutationIsCurrent(mutation)) return { stale: true };
        return { error };
      }
    }

    function finishMutation(mutation, result, operationError) {
      if (!mutationIsCurrent(mutation)) return snapshot();
      if (result.stale) return snapshot();
      const selectionChanged = mutation.kind === 'launch'
        && state.selectionRevision !== mutation.selectionRevision;
      if (selectionChanged) {
        state.launchState = 'idle';
        state.launchError = null;
        state.launchMessage = '';
      }
      const sessionConfirmed = mutation.kind === 'launch'
        && !result.error
        && result.session
        && result.session.state === 'active'
        && result.session.game_id === mutation.requestedID;
      if (result.error) {
        if (mutation.kind === 'launch' && !selectionChanged) {
          state.launchState = 'launch_error';
          state.launchError = errorSnapshot(result.error, 'The launch could not be confirmed by the local host.');
          state.launchMessage = privacyMessage(result.error, 'The launch could not be confirmed by the local host.');
        }
        sessionFailure(result.error, result.error.code === 'MALFORMED_RESPONSE' ? 'malformed' : 'unavailable');
        state.sessionMessage = mutation.kind === 'attach' || mutation.kind === 'detach'
          ? privacyMessage(result.error, 'The input operation could not be confirmed.')
          : privacyMessage(result.error, 'The local host session could not be reconciled.');
      } else if (mutation.kind === 'attach' || mutation.kind === 'detach') {
        const reconciled = result.session;
        const expected = mutation.kind === 'attach' ? 'attached' : 'detached';
        const inputConfirmed = !operationError
          && mutation.inputResponseValid
          && reconciled
          && reconciled.state === 'active'
          && reconciled.input
          && reconciled.input.state === expected;
        if (inputConfirmed) {
          state.sessionPhase = 'active';
          state.sessionMessage = mutation.kind === 'attach' ? 'Input attached.' : 'Input detached.';
        } else {
          if (operationError && operationError.code === 'MALFORMED_RESPONSE' && reconciled && reconciled.state === 'active') {
            state.sessionPhase = 'malformed';
            state.sessionWarning = errorSnapshot(operationError, 'The local host returned an invalid input response.');
          } else {
            state.sessionPhase = reconciled ? sessionViewState(reconciled) : 'error';
          }
          state.sessionError = errorSnapshot(
            operationError || createError('SESSION_POSTCONDITION_FAILED', 'The local host did not confirm the input change.'),
            'The input operation could not be completed.',
          );
          state.sessionMessage = privacyMessage(state.sessionError, 'The input operation could not be completed.');
        }
      } else if (mutation.kind === 'launch' && !selectionChanged) {
        const reconciled = result.session;
        if (sessionConfirmed && !operationError) {
          state.sessionPhase = 'active';
          state.launchState = 'launch_success';
          state.launchError = null;
          state.launchMessage = 'launch_success: session accepted by the local host.';
          state.sessionMessage = '';
        } else {
          state.sessionPhase = reconciled.state === 'failed' ? 'error' : sessionViewState(reconciled);
          state.launchState = 'launch_error';
          state.launchError = errorSnapshot(
            operationError || createError('SESSION_POSTCONDITION_FAILED', 'The local host did not confirm the requested active session.'),
            'The launch could not be confirmed by the local host.',
          );
          state.launchMessage = privacyMessage(state.launchError, 'The launch could not be confirmed by the local host.');
          state.sessionMessage = state.launchMessage;
        }
      } else if (mutation.kind === 'launch') {
        state.sessionPhase = sessionViewState(result.session);
        if (operationError) {
          state.sessionError = errorSnapshot(operationError, 'The launch could not be confirmed by the local host.');
          state.sessionMessage = privacyMessage(operationError, 'The launch could not be confirmed by the local host.');
        } else {
          state.sessionError = null;
          state.sessionMessage = '';
        }
      } else {
        const reconciled = result.session;
        if (!operationError && mutation.stopResponseValid && reconciled.state === 'idle') {
          state.sessionPhase = 'stopped';
          state.sessionMessage = 'Session stopped.';
        } else {
          if (operationError && operationError.code === 'MALFORMED_RESPONSE' && reconciled.state === 'idle') {
            state.sessionPhase = 'malformed';
            state.sessionWarning = errorSnapshot(operationError, 'The local host returned an invalid stop response.');
          } else {
            state.sessionPhase = 'error';
          }
          state.sessionError = errorSnapshot(
            operationError || createError('SESSION_POSTCONDITION_FAILED', 'The local host did not confirm that the session stopped.'),
            'The session could not be stopped.',
          );
          state.sessionMessage = privacyMessage(state.sessionError, 'The session could not be stopped.');
        }
      }
      state.activeMutation = null;
      state.mutationMessage = '';
      if (sessionConfirmed && mutation.requestedID && mutation.requestedTitle) {
        retainedSessionTitleID = mutation.requestedID;
        retainedSessionTitle = mutation.requestedTitle;
      }
      const next = emit();
      if (sessionConfirmed && state.libraryView === 'home') {
        return reconcileHomeLaunchRails({ preserveLaunch: true });
      }
      return next;
    }

    async function runMutation(mutation, operation) {
      state.activeMutation = mutation.kind;
      state.mutationMessage = '';
      state.sessionError = null;
      state.sessionWarning = null;
      state.sessionMessage = '';
      if (mutation.kind === 'stop') state.sessionPhase = 'stopping';
      else if (mutation.kind === 'launch') state.sessionPhase = 'loading';
      if (mutation.kind === 'launch') {
        state.launchState = 'launching';
        state.launchError = null;
        state.launchMessage = '';
      }
      emit();
      let operationError = null;
      try {
        const payload = await operation();
        mutation.stopResponseValid = mutation.kind === 'stop';
        if (mutation.kind === 'launch') {
          mutation.launchResponse = validateLaunchSuccess(payload, mutation.requestedID);
          rememberFlight(mutation.launchResponse);
        } else if (mutation.kind === 'stop') {
          const stopped = validateStopSuccess(payload);
          mutation.stopResponseValid = Boolean(stopped);
          rememberFlight(stopped);
        }
        else mutation.inputResponseValid = Boolean(validateInputMutationSuccess(payload));
      } catch (error) {
        operationError = error;
      }
      const reconciled = await reconcileMutation(mutation);
      return finishMutation(mutation, reconciled, operationError);
    }

    function mutationConflict() {
      state.mutationMessage = 'A session transition is already in progress.';
      state.sessionMessage = state.mutationMessage;
      return emit();
    }

    // The play pane calls this when it opens and again when that pane refreshes.
    // A newer open replaces an in-flight load so a stale reply cannot win.
    async function ensurePlayContext() {
      const generation = ++playContextGeneration;
      const selectionRevision = state.selectionRevision;
      const pickEpochAtStart = pickEpoch;
      const selected = state.selectedLiveGame;
      state.playOptionRows = [];
      state.playOptionState = 'loading';
      emit();
      const titlesPromise = request(fetchImpl, titlesPath()).catch(() => null);
      const prefsPromise = request(fetchImpl, editionPreferencesPath()).catch(() => null);
      const titlesPayload = await titlesPromise;
      const prefsPayload = await prefsPromise;
      if (generation !== playContextGeneration || selectionRevision !== state.selectionRevision) return snapshot();
      if (titlesPayload) {
        try {
          state.libraryTitles = Object.freeze(parseLibraryTitles(titlesPayload));
        } catch (_) {
          state.libraryTitles = [];
        }
      }
      if (prefsPayload && Array.isArray(prefsPayload.preferences)) {
        const fetched = {};
        const refreshed = new Map();
        const kept = new Set(confirmedLocalKeys);
        prefsPayload.preferences.forEach(pref => {
          if (!pref || typeof pref.game_id !== 'string' || !pref.game_id.trim()) return;
          const gameID = pref.game_id.trim();
          const key = canonicalEditionQuery(pref.query);
          const ownedTitle = titleForPreference(state.libraryTitles, gameID);
          const titleID = ownedTitle && typeof ownedTitle.title_id === 'string' ? ownedTitle.title_id : '';
          // A pick that is pending, or that started or saved after this GET
          // began, is newer than this response, so the title keeps its keys.
          if (titleID && (pendingPickRevisions.has(titleID)
              || (lastPickEpochs.get(titleID) || 0) > pickEpochAtStart)) {
            for (const owned of titleChoiceKeys.get(titleID) || []) kept.add(owned);
            return;
          }
          if (key) fetched[key] = gameID;
          fetched[gameID] = gameID;
          if (!titleID) return;
          // Otherwise the fetched preference replaces the title's owned keys,
          // including a choice this browser saved before another client changed it.
          if (!refreshed.has(titleID)) {
            refreshed.set(titleID, []);
            for (const stale of titleChoiceKeys.get(titleID) || []) {
              confirmedLocalKeys.delete(stale);
              kept.delete(stale);
            }
          }
          const owned = refreshed.get(titleID);
          if (key && !owned.includes(key)) owned.push(key);
          if (!owned.includes(gameID)) owned.push(gameID);
          titleChoiceKeys.set(titleID, owned);
        });
        confirmedPicks = Object.fromEntries(Object.entries(confirmedPicks)
          .filter(([key]) => kept.has(key)));
        for (const [key, id] of Object.entries(fetched)) {
          if (!kept.has(key)) confirmedPicks[key] = id;
        }
      }
      publishPlayPicks();
      if (!titlesPayload || !Array.isArray(titlesPayload.titles)) {
        state.playOptionState = 'error';
        return emit();
      }
      const rawTitle = titleForGame(titlesPayload.titles.filter(Boolean), selected);
      if (rawTitle && (
        typeof rawTitle.title_id !== 'string' || !rawTitle.title_id.trim()
        || !Array.isArray(rawTitle.options) || rawTitle.options.length === 0
        || rawTitle.options.some(option => !option || typeof option.source_game_id !== 'string' || !option.source_game_id.trim())
      )) {
        state.playOptionState = 'error';
        state.playContextLoaded = true;
        return emit();
      }
      const title = titleForGame(state.libraryTitles, selected);
      const knownRows = choiceGameRows(selected, state.games);
      const missing = titleOptionList(title).filter(option => !findGameRow(knownRows, option.source_game_id));
      try {
        const rows = await Promise.all(missing.map(async option => {
          const id = option.source_game_id;
          return parseDetail(await request(fetchImpl, gameDetailPath(id)), id);
        }));
        if (generation !== playContextGeneration || selectionRevision !== state.selectionRevision) return snapshot();
        state.playOptionRows = Object.freeze(rows);
        state.playOptionState = 'ready';
      } catch (_) {
        if (generation !== playContextGeneration || selectionRevision !== state.selectionRevision) return snapshot();
        state.playOptionRows = [];
        state.playOptionState = 'error';
      }
      state.playContextLoaded = true;
      return emit();
    }

    function playSelection(game) {
      if (!game) return game;
      const resolved = resolvePlay(game, state.libraryTitles, state.playPicks,
        [...state.games, ...state.playOptionRows], state.playOptionState);
      return resolved.game || game;
    }

    function chooseBackend(sourceGameID) {
      const id = typeof sourceGameID === 'string' ? sourceGameID.trim() : '';
      if (!id) return snapshot();
      const row = findGameRow(choiceGameRows(state.selectedLiveGame, [...state.games, ...state.playOptionRows]), id);
      if (row) rememberPlayPick(row);
      return selectGame(id);
    }

    function rememberPlayPick(game) {
      if (!game || !game.id) return;
      const title = titleForGame(state.libraryTitles, game);
      const options = viableTitleOptions(title, choiceGameRows(game, [...state.games, ...state.playOptionRows]));
      if (options.length < 2) return;
      const query = game.title || '';
      const platform = game.system || '';
      if (!query) return;
      const localPick = { [game.id]: game.id };
      if (title && title.title_id) localPick[title.title_id] = game.id;
      const canonicalQuery = canonicalEditionQuery(query);
      if (canonicalQuery) localPick[canonicalQuery] = game.id;
      const titleKey = title.title_id;
      const revision = ++playPickRevision;
      pendingPickRevisions.set(titleKey, revision);
      lastPickEpochs.set(titleKey, ++pickEpoch);
      const pendingKeys = pendingPickKeys.get(titleKey) || new Set();
      Object.keys(localPick).forEach(key => pendingKeys.add(key));
      pendingPickKeys.set(titleKey, pendingKeys);
      // The pick shows immediately; confirmed picks change only when a save
      // succeeds, so a failed later choice falls back to the last saved one.
      localPlayPicks = { ...localPlayPicks, ...localPick };
      publishPlayPicks();
      // Keep writes for one title in user order. A later pending choice remains
      // visible while an earlier save resolves, but rollback uses confirmed data.
      const priorSave = playPickSaves.get(titleKey) || Promise.resolve();
      const save = priorSave.then(() => request(fetchImpl, editionPreferencesPath(), {
        method: 'PUT',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({ query, platform, game_id: game.id }),
      })).then(() => {
        // Saves for one title run in order, so each success is the household
        // choice until a later save lands. A newer pending pick stays visible.
        confirmPlayPick(titleKey, localPick);
        if (pendingPickRevisions.get(titleKey) === revision) settlePendingPicks(titleKey);
        publishPlayPicks();
      }, () => {
        if (pendingPickRevisions.get(titleKey) !== revision) return;
        settlePendingPicks(titleKey);
        publishPlayPicks();
        const currentTitle = titleForGame(state.libraryTitles, state.selectedLiveGame);
        if (!currentTitle || currentTitle.title_id !== title.title_id) return;
        ++playContextGeneration;
        state.playOptionRows = [];
        state.playOptionState = 'error';
        state.playOptionError = 'Could not save the backend choice. Retry detail.';
        emit();
      });
      playPickSaves.set(titleKey, save);
      void save.then(() => {
        if (playPickSaves.get(titleKey) === save) playPickSaves.delete(titleKey);
      });
    }

    function launchAllowed(selected) {
      if (launchBlockReason(selected)) return false;
      if (!state.sessionStarted) return true;
      if (state.sessionAuthority !== 'authoritative') return false;
      if (!state.session || !['idle', 'stopped', 'active'].includes(state.sessionPhase)) return false;
      return !(state.session.state === 'active' && state.session.game_id === selected.id);
    }

    async function launchLegacy(selected) {
      const selectionRevision = state.selectionRevision;
      const sequence = ++state.launchSequence;
      state.playOriginPane = state.playOriginPane || 'detail';
      rememberPlayPick(selected);
      state.launchState = 'launching';
      state.launchError = null;
      state.launchMessage = '';
      emit();
      try {
        const stamp = clientStamp(state.flightId);
        postUIEvent('ui.launch', { game_id: selected.id, title: selected.title || '' });
        const requestSpec = launchRequest(selected, stamp);
        const response = await request(fetchImpl, requestSpec.path, requestSpec.options);
        validateLaunchSuccess(response, selected.id);
        if (sequence !== state.launchSequence || selectionRevision !== state.selectionRevision) return snapshot();
        state.launchState = 'launch_success';
        state.launchMessage = '';
        return emit();
      } catch (error) {
        if (sequence !== state.launchSequence || selectionRevision !== state.selectionRevision) return snapshot();
        state.launchState = 'launch_error';
        state.launchError = errorSnapshot(error, 'The launch could not be completed.');
        state.launchMessage = privacyMessage(error, 'The launch could not be completed.');
        return emit();
      }
    }

    async function launchSelected() {
      if (state.playOptionState !== 'ready') return emit();
      const selected = playSelection(state.selectedLiveGame);
      if (state.activeMutation) return mutationConflict();
      if (!selected) return snapshot();
      const choice = playChoiceFor(selected, state.libraryTitles, state.playPicks,
        [...state.games, ...state.playOptionRows]);
      if (choice.needsChoice) return emit();
      if (!launchAllowed(selected)) return emit();
      state.playOriginPane = 'detail';
      rememberPlayPick(selected);
      if (!state.sessionStarted) return launchLegacy(selected);
      const mutation = {
        kind: 'launch',
        sequence: ++state.launchSequence,
        selectionRevision: state.selectionRevision,
        requestedID: selected.id,
        requestedTitle: selected.title || '',
        launchResponse: null,
      };
      state.statusSequence += 1;
      return runMutation(mutation, async () => {
        const stamp = clientStamp(state.flightId);
        postUIEvent('ui.launch', { game_id: selected.id, title: selected.title || '' });
        const requestSpec = launchRequest(selected, stamp);
        return request(fetchImpl, requestSpec.path, requestSpec.options);
      });
    }

    async function stopSession() {
      if (state.activeMutation) return mutationConflict();
      if (
        state.sessionAuthority !== 'authoritative'
        || !state.sessionStarted
        || !state.session
        || state.session.state !== 'active'
      ) return emit();
      const mutation = {
        kind: 'stop',
        sequence: ++state.stopSequence,
        stopResponseValid: false,
      };
      state.statusSequence += 1;
      return runMutation(mutation, async () => {
        const stamp = clientStamp(state.flightId);
        postUIEvent('ui.stop', { game_id: state.session && state.session.game_id ? state.session.game_id : '' });
        const spec = stopRequest(stamp);
        return request(fetchImpl, spec.path, spec.options);
      });
    }

    function inputMutationAllowed(desired) {
      if (state.sessionAuthority !== 'authoritative' || !state.sessionStarted) return false;
      if (!state.session || state.session.state !== 'active' || !state.session.input) return false;
      if (state.session.execution !== 'fpga_native') return false;
      const current = state.session.input.state;
      if (current === 'starting' || current === 'reconnecting') return false;
      if (desired === 'attached') return current !== 'attached';
      if (desired === 'detached') return current === 'attached';
      return false;
    }

    async function mutateInput(kind) {
      if (state.activeMutation) return mutationConflict();
      const desired = kind === 'attach' ? 'attached' : 'detached';
      if (!inputMutationAllowed(desired)) return emit();
      const mutation = {
        kind,
        sequence: ++state.inputSequence,
        inputResponseValid: false,
      };
      state.statusSequence += 1;
      return runMutation(mutation, async () => {
        const spec = kind === 'attach' ? attachInputRequest() : detachInputRequest();
        return request(fetchImpl, spec.path, spec.options);
      });
    }

    async function attachInput() {
      return mutateInput('attach');
    }

    async function detachInput() {
      return mutateInput('detach');
    }

    // Physical keys reach a fes.keyboard.hid core only through the attached,
    // ready input stream of the authoritative active session.
    function keyboardHIDAllowed() {
      return Boolean(state.sessionAuthority === 'authoritative' && state.session &&
        state.session.state === 'active' && state.session.keyboard_hid === true &&
        state.session.input && state.session.input.state === 'attached' && state.session.input.ready);
    }

    function mouseAllowed() {
      return Boolean(state.sessionAuthority === 'authoritative' && state.session && state.session.state === 'active' &&
        state.session.mouse_relative && state.session.input && state.session.input.state === 'attached' && state.session.input.ready);
    }
    let mouseQueue = Promise.resolve();
    let mousePending = 0;
    // Track both the latest queued intent and the latest request the host
    // confirmed. A full queue drops motion only; when one pending report is
    // the only unconfirmed source of a button state, keep one later event as
    // a fallback if that report fails.
    let mouseQueued = { binding: null, buttons: 0, sequence: 0 };
    let mouseConfirmed = { binding: null, buttons: 0 };
    let mouseSequence = 0;
    const mouseButtonRetries = new Map();
    const mousePendingButtons = new Map();
    function sendMouseRelative(dx, dy, buttons) {
      if (![dx,dy,buttons].every(Number.isInteger) || dx < -32768 || dx > 32767 || dy < -32768 || dy > 32767 || buttons < 0 || buttons > 3 || !mouseAllowed()) return Promise.resolve(false);
      const binding = state.session.mouse_binding;
      const buttonsChange = mouseQueued.binding !== binding || mouseQueued.buttons !== buttons;
      const unconfirmedButtons = mouseConfirmed.binding !== binding || mouseConfirmed.buttons !== buttons;
      const retryKey = JSON.stringify([binding, buttons]);
      const pendingButtonReports = mousePendingButtons.get(retryKey) || 0;
      const keepButtonRetry = mousePending >= 64 && !buttonsChange && unconfirmedButtons &&
        pendingButtonReports === 1 && !mouseButtonRetries.has(retryKey);
      if (mousePending >= 64 && !buttonsChange && !keepButtonRetry && (dx || dy || buttons)) return Promise.resolve(false);
      const sequence = ++mouseSequence;
      if (keepButtonRetry) mouseButtonRetries.set(retryKey, sequence);
      mouseQueued = { binding, buttons, sequence };
      mousePending += 1;
      mousePendingButtons.set(retryKey, pendingButtonReports + 1);
      let confirmed = false;
      const task = mouseQueue.then(async () => {
        if (!mouseAllowed() || state.session.mouse_binding !== binding) return false;
        const spec = mouseEventRequest(dx,dy,buttons);
        try {
          await request(fetchImpl,spec.path,spec.options);
          mouseConfirmed = { binding, buttons };
          confirmed = true;
          return true;
        }
        catch (_) { return false; } // Unconfirmed motion is never retried.
      }).finally(() => {
        if (!confirmed && mouseQueued.sequence === sequence) mouseQueued = mouseConfirmed;
        if (mouseButtonRetries.get(retryKey) === sequence) mouseButtonRetries.delete(retryKey);
        const pending = mousePendingButtons.get(retryKey) || 1;
        if (pending === 1) mousePendingButtons.delete(retryKey);
        else mousePendingButtons.set(retryKey, pending - 1);
        mousePending -= 1;
      });
      mouseQueue = task.catch(() => false);
      return task;
    }

    // HID events are delivered one at a time in event order, so a quick tap's
    // release cannot overtake its press. A release the host did not confirm
    // stays pending and is retried before the next event and on a short,
    // bounded timer; releasing an idle key is harmless.
    const keyboardHIDRetryMs = 250;
    const keyboardHIDRetryLimit = 8;
    const keyboardHIDPendingReleases = new Set();
    let keyboardHIDQueue = Promise.resolve();
    let keyboardHIDRetryTimer = null;
    let keyboardHIDRetries = 0;

    async function postKeyboardHID(usage, down) {
      const spec = keyboardHIDEventRequest(usage, down);
      try {
        await request(fetchImpl, spec.path, spec.options);
        return true;
      } catch (_) {
        return false;
      }
    }

    function enqueueKeyboardHID(job) {
      const result = keyboardHIDQueue.then(job);
      keyboardHIDQueue = result.catch(() => false);
      return result;
    }

    async function retryKeyboardHIDReleases(except) {
      for (const pending of Array.from(keyboardHIDPendingReleases)) {
        if (pending !== except && await postKeyboardHID(pending, false)) keyboardHIDPendingReleases.delete(pending);
      }
    }

    function settleKeyboardHIDRetries() {
      if (keyboardHIDPendingReleases.size === 0) {
        keyboardHIDRetries = 0;
        return;
      }
      if (keyboardHIDRetryTimer !== null || keyboardHIDRetries >= keyboardHIDRetryLimit) return;
      keyboardHIDRetries += 1;
      keyboardHIDRetryTimer = setTimeout(() => {
        keyboardHIDRetryTimer = null;
        void flushKeyboardHID();
      }, keyboardHIDRetryMs);
      keyboardHIDRetryTimer?.unref?.();
    }

    async function deliverKeyboardHID(usage, down) {
      if (!keyboardHIDAllowed()) {
        if (!down) keyboardHIDPendingReleases.add(usage);
        return false;
      }
      await retryKeyboardHIDReleases(usage);
      const delivered = await postKeyboardHID(usage, down);
      if (down || delivered) keyboardHIDPendingReleases.delete(usage);
      else keyboardHIDPendingReleases.add(usage);
      settleKeyboardHIDRetries();
      return delivered;
    }

    // A press needs an attached HID session now; a release is always queued
    // so an unconfirmed one is retried rather than dropped.
    function sendKeyboardHID(usage, down) {
      if (!Number.isInteger(usage) || usage <= 0) return Promise.resolve(false);
      if (down && !keyboardHIDAllowed()) return Promise.resolve(false);
      return enqueueKeyboardHID(() => deliverKeyboardHID(usage, Boolean(down)));
    }

    function flushKeyboardHID() {
      if (keyboardHIDPendingReleases.size === 0) return Promise.resolve(true);
      return enqueueKeyboardHID(async () => {
        if (keyboardHIDAllowed()) await retryKeyboardHIDReleases();
        settleKeyboardHIDRetries();
        return keyboardHIDPendingReleases.size === 0;
      });
    }

    function catalogViewSort(collection, extraSort) {
      if (extraSort !== undefined) return extraSort;
      return catalogEffectiveSort({
        libraryView: state.libraryView,
        collection,
        sort: state.sort,
      });
    }

    function catalogExtras(cursor, overrides) {
      const extra = overrides && typeof overrides === 'object' ? overrides : {};
      const extras = { grouped: 1 };
      const collection = extra.collection !== undefined ? extra.collection : state.collection;
      if (collection) extras.collection = collection;
      if (state.libraryView !== 'home') {
        if (state.platformQuery) extras.platform = state.platformQuery;
        if (state.filters.region) extras.region = state.filters.region;
        if (state.filters.genre) extras.genre = state.filters.genre;
        if (state.filters.year) extras.year = state.filters.year;
        if (state.filters.availability) extras.availability = state.filters.availability;
      }
      if (state.filters.hide_prerelease) extras.hide_prerelease = 1;
      if (state.filters.hide_hacks) extras.hide_hacks = 1;
      const sort = catalogViewSort(collection, extra.sort);
      if (sort && sort !== 'title' && sort !== 'recents') extras.sort = sort;
      if (cursor) extras.cursor = cursor;
      if (Number(extra.limit) > 0) extras.limit = extra.limit;
      return extras;
    }

    function flattenHomeGames(rails) {
      const seen = new Set();
      const games = [];
      const views = [];
      (rails || []).forEach(rail => {
        (rail.gameViews || []).forEach(view => {
          if (!view || !view.live || seen.has(view.live.id)) return;
          seen.add(view.live.id);
          games.push(view.live);
          views.push(view);
        });
      });
      state.games = Object.freeze(games);
      state.gameViews = Object.freeze(views);
      state.metadataFallbackCount = metadataFallbackCount(views);
    }

    function replaceHomeRailGame(updated) {
      if (!state.homeRails || !state.homeRails.length) return;
      state.homeRails = Object.freeze(state.homeRails.map(rail => {
        const views = rail.gameViews.map(view => (
          view.live.id === updated.id
            ? Object.freeze({ live: updated, presentation: view.presentation })
            : view
        ));
        return Object.freeze({ ...rail, gameViews: Object.freeze(views) });
      }));
    }

    function replaceGame(updated) {
      const index = state.games.findIndex(game => game.id === updated.id);
      if (index >= 0) {
        const games = state.games.slice();
        const views = state.gameViews.slice();
        games[index] = updated;
        views[index] = Object.freeze({
          live: updated,
          presentation: views[index] ? views[index].presentation : enrich(updated).presentation,
        });
        state.games = Object.freeze(games);
        state.gameViews = Object.freeze(views);
        replaceHomeRailGame(updated);
        if (state.selectedLiveGame && state.selectedLiveGame.id === updated.id) {
          state.selectedLiveGame = updated;
          state.selectedGameView = views[index];
        }
      } else if (state.selectedLiveGame && state.selectedLiveGame.id === updated.id) {
        state.selectedLiveGame = updated;
        if (state.selectedGameView) {
          state.selectedGameView = Object.freeze({ live: updated, presentation: state.selectedGameView.presentation });
        }
        replaceHomeRailGame(updated);
      }
    }

    function clearHomePlatformFilter() {
      state.platformQuery = '';
      state.filters = Object.freeze({
        ...state.filters,
        system: '',
      });
    }

    function homeRailSort(spec) {
      if (spec && spec.sort !== undefined && spec.sort !== '') return spec.sort;
      return collectionFetchSort(spec && spec.id);
    }

    function homeRailSpecByID(id) {
      const smart = HOME_SMART_RAILS.find(rail => rail.id === id);
      if (smart) return { id: smart.id, name: smart.name, kind: 'smart', sort: homeRailSort(smart) };
      const collection = (state.collections || []).find(item => item && item.id === id);
      if (collection) return { id: collection.id, name: collection.name || collection.id, kind: 'custom', sort: 'title' };
      return null;
    }

    async function fetchHomeRailSpec(spec) {
      try {
        const extras = {
          collection: spec.id,
          limit: HOME_RAIL_LIMIT,
          sort: homeRailSort(spec),
        };
        const result = await request(fetchImpl, gamesPath('', catalogExtras('', extras)));
        return { spec, result, error: null };
      } catch (error) {
        return { spec, result: null, error };
      }
    }

    function materializeHomeRail(item, previousByID) {
      if (item.error) return { rail: null, error: true };
      const games = parseCatalog(item.result);
      if (!games.length) return { rail: null, error: false };
      return {
        rail: Object.freeze({
          id: item.spec.id,
          name: item.spec.name,
          gameViews: Object.freeze(games.map(game => retainPresentation(game, previousByID.get(game.id)))),
        }),
        error: false,
      };
    }

    function capCustomHomeRails(rails) {
      const smartIDs = HOME_SMART_RAILS.map(item => item.id);
      const customIDs = (state.collections || []).map(item => item.id);
      const smart = HOME_SMART_RAILS.map(item => rails.find(rail => rail.id === item.id)).filter(Boolean);
      const custom = rails
        .filter(rail => !smartIDs.includes(rail.id))
        .sort((left, right) => {
          const leftIndex = customIDs.indexOf(left.id);
          const rightIndex = customIDs.indexOf(right.id);
          return (leftIndex < 0 ? Number.MAX_SAFE_INTEGER : leftIndex)
            - (rightIndex < 0 ? Number.MAX_SAFE_INTEGER : rightIndex);
        })
        .slice(0, HOME_CUSTOM_RAIL_CAP);
      return smart.concat(custom);
    }

    function insertHomeRail(rails, rail, spec) {
      const next = rails.filter(item => item.id !== spec.id);
      if (rail) {
        const smartIDs = HOME_SMART_RAILS.map(item => item.id);
        if (spec.kind === 'smart') {
          const desired = smartIDs.indexOf(spec.id);
          let index = next.findIndex(item => {
            const other = smartIDs.indexOf(item.id);
            return other === -1 || other > desired;
          });
          if (index < 0) index = next.length;
          next.splice(index, 0, rail);
        } else {
          const customIDs = (state.collections || []).map(item => item.id);
          const desired = customIDs.indexOf(spec.id);
          let index = next.findIndex(item => {
            if (smartIDs.includes(item.id)) return false;
            const other = customIDs.indexOf(item.id);
            return other === -1 || other > desired;
          });
          if (index < 0) index = next.length;
          next.splice(index, 0, rail);
        }
      }
      return capCustomHomeRails(next);
    }

    function applyHomeRails(rails, failed, firstError, options) {
      state.homeRails = Object.freeze(rails);
      state.homeRailFailures = failed;
      flattenHomeGames(rails);
      if (!rails.length && failed > 0) {
        state.catalogState = 'catalog_error';
        state.catalogError = errorSnapshot(firstError, 'The catalog could not be loaded.');
        state.hostState = 'unavailable';
        return emit();
      }
      state.catalogState = 'populated';
      state.catalogError = null;
      state.hostState = 'ready';
      state.metadataState = presentationEnabled
        ? 'metadata_idle'
        : (state.metadataFallbackCount ? 'metadata_fallback' : 'curated');
      if (options && options.preserveLaunch) rebindSelectedHomeGame();
      else reconcileSelection();
      const generation = state.requestSequence;
      emit();
      return emitHydratedSessionLive(() => generation === state.requestSequence);
    }

    const homeRailSequences = Object.create(null);
    let homeLaunchReconcileSequence = 0;

    function bumpHomeRailSequence(railID) {
      const generation = (homeRailSequences[railID] || 0) + 1;
      homeRailSequences[railID] = generation;
      return generation;
    }

    function currentHomeRail(railID) {
      return (state.homeRails || []).find(rail => rail.id === railID) || null;
    }

    function pushHomeRailIfCurrent(rails, railID, generation, nextRail) {
      if (homeRailSequences[railID] === generation) {
        if (nextRail) rails.push(nextRail);
        return;
      }
      const current = currentHomeRail(railID);
      if (current) rails.push(current);
    }

    function replaceStaleBuiltHomeRails(rails, generations) {
      return rails.reduce((next, rail) => {
        if (generations[rail.id] === undefined || homeRailSequences[rail.id] === generations[rail.id]) {
          next.push(rail);
          return next;
        }
        const current = currentHomeRail(rail.id);
        if (current) next.push(current);
        return next;
      }, []);
    }

    async function loadHomeRails() {
      const sequence = ++state.requestSequence;
      state.libraryView = 'home';
      state.collection = '';
      clearHomePlatformFilter();
      state.nextCursor = '';
      state.loadingMore = false;
      state.catalogState = 'loading';
      state.catalogError = null;
      state.homeRails = Object.freeze([]);
      emit();
      const previousByID = new Map(state.gameViews.map(view => [view.live.id, view.presentation]));
      const smartSpecs = HOME_SMART_RAILS.map(rail => ({
        id: rail.id,
        name: rail.name,
        kind: 'smart',
        sort: homeRailSort(rail),
      }));
      const railGenerations = Object.create(null);
      smartSpecs.forEach(spec => {
        railGenerations[spec.id] = bumpHomeRailSequence(spec.id);
      });
      const smartItems = await Promise.all(smartSpecs.map(fetchHomeRailSpec));
      if (sequence !== state.requestSequence) return snapshot();
      const rails = [];
      let failed = 0;
      let firstError = null;
      smartItems.forEach(item => {
        const railID = item.spec.id;
        if (homeRailSequences[railID] !== railGenerations[railID]) {
          pushHomeRailIfCurrent(rails, railID, railGenerations[railID], null);
          return;
        }
        const materialized = materializeHomeRail(item, previousByID);
        if (materialized.error) {
          failed += 1;
          if (!firstError) firstError = item.error;
          return;
        }
        pushHomeRailIfCurrent(rails, railID, railGenerations[railID], materialized.rail);
      });
      const collections = state.collections || [];
      const smartIDs = HOME_SMART_RAILS.map(item => item.id);
      for (let index = 0; index < collections.length; index += 1) {
        const customKept = rails.filter(rail => !smartIDs.includes(rail.id)).length;
        if (customKept >= HOME_CUSTOM_RAIL_CAP) break;
        const collection = collections[index];
        if (!collection || !collection.id) continue;
        railGenerations[collection.id] = bumpHomeRailSequence(collection.id);
        const item = await fetchHomeRailSpec({
          id: collection.id,
          name: collection.name || collection.id,
          kind: 'custom',
          sort: 'title',
        });
        if (sequence !== state.requestSequence) return snapshot();
        if (homeRailSequences[collection.id] !== railGenerations[collection.id]) {
          pushHomeRailIfCurrent(rails, collection.id, railGenerations[collection.id], null);
          continue;
        }
        const materialized = materializeHomeRail(item, previousByID);
        if (materialized.error) {
          failed += 1;
          if (!firstError) firstError = item.error;
          continue;
        }
        pushHomeRailIfCurrent(rails, collection.id, railGenerations[collection.id], materialized.rail);
      }
      const overlappedReconcile = Object.keys(railGenerations).some(
        id => homeRailSequences[id] !== railGenerations[id],
      );
      return applyHomeRails(
        replaceStaleBuiltHomeRails(rails, railGenerations),
        failed,
        firstError,
        {
          preserveLaunch: state.launchState === 'launch_success' && overlappedReconcile,
        },
      );
    }

    function rebindSelectedHomeGame() {
      if (!state.selectedLiveGame) return;
      const index = state.games.findIndex(game => game.id === state.selectedLiveGame.id);
      if (index < 0) return;
      state.selectedLiveGame = state.games[index];
      state.selectedGameView = state.gameViews[index];
    }

    async function reconcileHomeRail(railID, options) {
      if (state.libraryView !== 'home') return emit();
      const spec = homeRailSpecByID(railID);
      if (!spec) return emit();
      const requestGeneration = state.requestSequence;
      const sequence = bumpHomeRailSequence(railID);
      const item = await fetchHomeRailSpec(spec);
      if (
        requestGeneration !== state.requestSequence
        || homeRailSequences[railID] !== sequence
        || state.libraryView !== 'home'
      ) return snapshot();
      const previousByID = new Map(state.gameViews.map(view => [view.live.id, view.presentation]));
      const materialized = materializeHomeRail(item, previousByID);
      if (materialized.error) return emit();
      const rails = insertHomeRail((state.homeRails || []).slice(), materialized.rail, spec);
      state.homeRails = Object.freeze(rails);
      flattenHomeGames(rails);
      if (options && options.preserveLaunch) rebindSelectedHomeGame();
      else reconcileSelection();
      emit();
      return emitHydratedSessionLive(() => (
        requestGeneration === state.requestSequence
        && homeRailSequences[railID] === sequence
        && state.libraryView === 'home'
      ));
    }

    function homeLaunchRailBatchIsStale(batch, requestGeneration) {
      return batch !== homeLaunchReconcileSequence
        || requestGeneration !== state.requestSequence
        || state.libraryView !== 'home';
    }

    async function reconcileHomeLaunchRails(options) {
      const batch = ++homeLaunchReconcileSequence;
      const requestGeneration = state.requestSequence;
      let next = emit();
      for (const railID of HOME_LAUNCH_RECONCILE_RAILS) {
        if (homeLaunchRailBatchIsStale(batch, requestGeneration)) return snapshot();
        next = await reconcileHomeRail(railID, options);
        if (homeLaunchRailBatchIsStale(batch, requestGeneration)) return snapshot();
      }
      return next;
    }

    async function reloadVisibleCatalog(query) {
      state.query = String(query || '').trim();
      if (state.libraryView === 'home') return loadHomeRails();
      return loadCatalog(state.query);
    }

    async function searchVisibleCatalog(query) {
      state.query = String(query || '').trim();
      if (state.libraryView === 'home') {
        if (state.query) return setLibraryNav('', '');
        return loadHomeRails();
      }
      return loadCatalog(state.query);
    }

    function adoptSearchQuery(query) {
      state.query = String(query || '').trim();
      return snapshot();
    }

    async function loadCatalog(query) {
      const sequence = ++state.requestSequence;
      state.query = String(query || '').trim();
      state.nextCursor = '';
      state.catalogState = 'loading';
      state.catalogError = null;
      emit();
      try {
        const extras = catalogExtras();
        const result = await request(fetchImpl, gamesPath(state.query, extras));
        if (sequence !== state.requestSequence) return snapshot();
        const previousByID = new Map(state.gameViews.map(view => [view.live.id, view.presentation]));
        const games = parseCatalog(result);
        const gameViews = Object.freeze(games.map(game => retainPresentation(game, previousByID.get(game.id))));
        state.games = games;
        state.gameViews = gameViews;
        state.nextCursor = typeof result.next_cursor === 'string' ? result.next_cursor : '';
        state.metadataFallbackCount = metadataFallbackCount(gameViews);
        state.metadataState = presentationEnabled
          ? 'metadata_idle'
          : (state.metadataFallbackCount ? 'metadata_fallback' : 'curated');
        state.catalogState = 'populated';
        state.catalogError = null;
        state.hostState = 'ready';
        reconcileSelection();
        emit();
        return emitHydratedSessionLive(() => sequence === state.requestSequence);
      } catch (error) {
        if (sequence !== state.requestSequence) return snapshot();
        state.catalogState = 'catalog_error';
        state.catalogError = errorSnapshot(error, 'The catalog could not be loaded.');
        state.hostState = 'unavailable';
        return emit();
      }
    }

    async function loadMoreCatalog() {
      if (!state.nextCursor || state.catalogState === 'loading' || state.loadingMore) return snapshot();
      state.loadingMore = true;
      const sequence = ++state.requestSequence;
      try {
        const extras = catalogExtras(state.nextCursor);
        const result = await request(fetchImpl, gamesPath(state.query, extras));
        if (sequence !== state.requestSequence) return snapshot();
        const more = parseCatalog(result);
        const games = Object.freeze(state.games.concat(more));
        const gameViews = Object.freeze(state.gameViews.concat(more.map(game => enrich(game))));
        state.games = games;
        state.gameViews = gameViews;
        state.nextCursor = typeof result.next_cursor === 'string' ? result.next_cursor : '';
        state.metadataFallbackCount = metadataFallbackCount(gameViews);
        emit();
        return emitHydratedSessionLive(() => sequence === state.requestSequence);
      } catch (error) {
        if (sequence !== state.requestSequence) return snapshot();
        return emit();
      } finally {
        state.loadingMore = false;
      }
    }

    async function openHome() {
      state.libraryView = 'home';
      state.collection = '';
      clearHomePlatformFilter();
      state.homeRails = Object.freeze([]);
      stampNav('home');
      return loadHomeRails();
    }

    async function setLibraryNav(collection, platform) {
      const custom = (state.collections || []).some(item => item && item.id === collection);
      if (collection === 'home' && !custom) {
        return openHome();
      }
      const allowed = {
        favorites: true, recents: true, continue: true, unplayed: true, recently_added: true,
      };
      state.libraryView = 'grid';
      state.homeRails = Object.freeze([]);
      state.collection = allowed[collection] || custom ? collection : '';
      state.platformQuery = String(platform || '').trim();
      state.filters = Object.freeze({
        ...state.filters,
        system: state.platformQuery,
      });
      stampNav('library');
      return loadCatalog(state.query);
    }

    async function refreshPlatforms() {
      try {
        const payload = await request(fetchImpl, '/api/v1/platforms');
        const list = payload && Array.isArray(payload.platforms) ? payload.platforms : [];
        state.platforms = Object.freeze(list.filter(item => item && typeof item.id === 'string' && item.id.trim()).map(item => Object.freeze({
          id: item.id,
          label: typeof item.label === 'string' && item.label.trim() ? item.label : systemLabel(item.id),
          game_count: Number.isFinite(item.game_count) ? item.game_count : 0,
          online: item.online === true,
          launchable: item.launchable === true,
        })));
      } catch (_) {
        if (!state.platforms.length) state.platforms = Object.freeze([]);
      }
    }

    async function loadPlatforms() {
      await refreshPlatforms();
      try {
        const settingsSequence = state.settingsSequence;
        const attract = await request(fetchImpl, '/api/v1/library/attract?limit=1');
        const idle = boundedAttractIdleSeconds(attract && attract.idle_seconds);
        if (settingsSequence === state.settingsSequence && idle > 0) {
          state.attractIdleSeconds = idle;
        }
      } catch (_) {
        /* attract idle stays at the last known value */
      }
      await refreshCollections();
      try {
        const facets = await request(fetchImpl, '/api/v1/library/facets');
        const genres = facets && Array.isArray(facets.genres)
          ? facets.genres.filter(item => typeof item === 'string' && item.trim()).map(item => item.trim())
          : [];
        const years = facets && Array.isArray(facets.years)
          ? facets.years.filter(item => typeof item === 'string' && item.trim()).map(item => item.trim())
          : [];
        state.facets = Object.freeze({ genres: Object.freeze(genres), years: Object.freeze(years) });
      } catch (_) {
        if (!state.facets) state.facets = Object.freeze({ genres: [], years: [] });
      }
      if (state.libraryView === 'home') return loadHomeRails();
      return emit();
    }

    async function toggleFavorite(gameOrID) {
      const id = typeof gameOrID === 'object' ? gameOrID && gameOrID.id : gameOrID;
      const game = (id && state.games.find(item => item.id === id)) || state.selectedLiveGame;
      if (!game) return snapshot();
      const next = game.favorite !== true;
      try {
        await request(fetchImpl, `/api/v1/library/favorites/${encodeURIComponent(game.id)}`, {
          method: next ? 'PUT' : 'DELETE',
        });
        replaceGame(Object.freeze({ ...game, favorite: next }));
        emit();
        if (state.libraryView === 'home') return reconcileHomeRail('favorites');
        return snapshot();
      } catch (error) {
        return emit();
      }
    }

    function applyCollection(item) {
      const parsed = parseCollection(item);
      if (!parsed) return;
      const next = (state.collections || []).filter(existing => existing.id !== parsed.id);
      next.push(parsed);
      next.sort((a, b) => (a.created_at - b.created_at) || (a.id < b.id ? -1 : a.id > b.id ? 1 : 0));
      state.collections = Object.freeze(next);
      state.collectionListSequence += 1;
    }

    function dropCollection(id) {
      state.collections = Object.freeze((state.collections || []).filter(item => item.id !== id));
      state.collectionListSequence += 1;
    }

    async function reloadCollections() {
      const sequence = ++state.collectionListSequence;
      const payload = await request(fetchImpl, '/api/v1/library/collections');
      if (sequence !== state.collectionListSequence) return;
      state.collections = parseCollectionList(payload);
    }

    async function refreshCollections() {
      try {
        await reloadCollections();
      } catch (_) {
        if (!state.collections) state.collections = Object.freeze([]);
      }
    }

    async function createCollection(name) {
      const trimmed = String(name || '').trim();
      const id = uniqueCollectionID(trimmed, (state.collections || []).map(item => item.id));
      try {
        const result = await request(fetchImpl, `/api/v1/library/collections/${encodeURIComponent(id)}?name=${encodeURIComponent(trimmed || id)}`, {
          method: 'PUT',
        });
        applyCollection(result && result.id ? result : { id, name: trimmed || id });
        await refreshCollections();
        return setLibraryNav(id, '');
      } catch (error) {
        emit();
        throw error;
      }
    }

    async function renameCollection(id, name) {
      const collectionID = String(id || '').trim();
      const trimmed = String(name || '').trim();
      if (!collectionID) return snapshot();
      try {
        const result = await request(fetchImpl, `/api/v1/library/collections/${encodeURIComponent(collectionID)}?name=${encodeURIComponent(trimmed || collectionID)}`, {
          method: 'PUT',
        });
        applyCollection(result && result.id ? result : { id: collectionID, name: trimmed || collectionID });
        await refreshCollections();
        return emit();
      } catch (error) {
        emit();
        throw error;
      }
    }

    async function deleteCollection(id) {
      const collectionID = String(id || '').trim();
      if (!collectionID) return snapshot();
      try {
        await request(fetchImpl, `/api/v1/library/collections/${encodeURIComponent(collectionID)}`, {
          method: 'DELETE',
        });
        dropCollection(collectionID);
        await refreshCollections();
        if (state.collection === collectionID) return setLibraryNav('', '');
        return emit();
      } catch (error) {
        return emit();
      }
    }

    async function toggleCollectionMember(collectionID, gameOrID) {
      const id = typeof gameOrID === 'object' ? gameOrID && gameOrID.id : gameOrID;
      const game = (id && state.games.find(item => item.id === id)) || state.selectedLiveGame;
      const collection = String(collectionID || '').trim();
      if (!game || !collection) return snapshot();
      const current = Array.isArray(game.collections) ? game.collections : [];
      const next = !current.includes(collection);
      try {
        await request(fetchImpl, `/api/v1/library/collections/${encodeURIComponent(collection)}/${encodeURIComponent(game.id)}`, {
          method: next ? 'PUT' : 'DELETE',
        });
        const collections = next
          ? Object.freeze(current.concat(collection))
          : Object.freeze(current.filter(item => item !== collection));
        replaceGame(Object.freeze({ ...game, collections }));
        emit();
        if (state.libraryView === 'home') return reconcileHomeRail(collection);
        if (!next && state.collection === collection) return loadCatalog(state.query);
        return snapshot();
      } catch (error) {
        return emit();
      }
    }

    function boundedAttractIdleSeconds(value) {
      const idle = Number(value);
      if (!Number.isFinite(idle) || idle <= 0) return 0;
      return idle > MAX_ATTRACT_IDLE_SECONDS ? MAX_ATTRACT_IDLE_SECONDS : Math.floor(idle);
    }

    function parseLibrarySettings(payload) {
      const videoProfile = payload && payload.video_profile !== undefined ? payload.video_profile : 'direct';
      if (!['direct', 'scanlines'].includes(videoProfile)) throw createError('INVALID_SETTINGS', 'Unknown video preference. Refresh settings before saving.');
      const idle = boundedAttractIdleSeconds(payload && payload.attract_idle_seconds);
      const regions = payload && Array.isArray(payload.preferred_regions)
        ? payload.preferred_regions.filter(item => typeof item === 'string' && item.trim()).map(item => item.trim().toLowerCase())
        : [];
      const libraries = payload && Array.isArray(payload.libraries)
        ? payload.libraries.filter(item => item && typeof item.system === 'string' && typeof item.root === 'string').map(item => Object.freeze({
          id: typeof item.id === 'string' ? item.id : '',
          system: item.system,
          root: item.root,
        }))
        : [];
      const targets = payload && Array.isArray(payload.targets)
        ? payload.targets.filter(item => item && typeof item.name === 'string').map(item => Object.freeze({
          name: item.name,
          address: typeof item.address === 'string' ? item.address : '',
          enabled: item.enabled === true,
          agent_configured: item.agent_configured === true,
		  target_id: typeof item.target_id === 'string' ? item.target_id : '',
        }))
        : [];
      const systems = payload && Array.isArray(payload.systems)
        ? payload.systems.filter(item => item && typeof item.id === 'string' && typeof item.label === 'string').map(item => Object.freeze({ id: item.id, label: item.label }))
        : [];
      return Object.freeze({
        attract_idle_seconds: idle > 0 ? idle : 60,
        preferred_regions: Object.freeze(regions),
        video_profile: videoProfile,
        libraries: Object.freeze(libraries),
        targets: Object.freeze(targets),
        selected_target: payload && typeof payload.selected_target === 'string' ? payload.selected_target : '',
        systems: Object.freeze(systems),
      });
    }

    function applyLibrarySettings(parsed, sequence) {
      if (sequence !== state.settingsSequence) return false;
      if (parsed.attract_idle_seconds > 0) state.attractIdleSeconds = parsed.attract_idle_seconds;
      state.librarySettings = parsed;
      return true;
    }

    async function loadSettings() {
      const sequence = state.settingsSequence;
      const payload = await request(fetchImpl, '/api/v1/library/settings');
      const parsed = parseLibrarySettings(payload);
      if (!applyLibrarySettings(parsed, sequence)) return snapshot();
      return emit();
    }

    async function refreshConnection() {
      try {
        const payload = await request(fetchImpl, '/api/v1/health');
        state.connection = parseConnection(payload && payload.target && payload.target.connection);
      } catch (_) {
        state.connection = Object.freeze({ state: 'disconnected', message: 'connection status unavailable' });
      }
      return emit();
    }

    let settingsWriteChain = Promise.resolve();

    async function writeLibrarySettings(next) {
      const sequence = state.settingsSequence;
      const payload = await request(fetchImpl, '/api/v1/library/settings', {
        method: 'PUT',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({
          attract_idle_seconds: next && next.attract_idle_seconds,
          preferred_regions: next && next.preferred_regions,
          video_profile: next && next.video_profile,
          libraries: next && next.libraries,
          targets: next && next.targets,
          selected_target: next && next.selected_target,
        }),
      });
      const parsed = parseLibrarySettings(payload);
      if (!applyLibrarySettings(parsed, sequence)) return snapshot();
      if (sequence === state.settingsSequence) state.settingsSequence += 1;
      emit();
      await refreshPlatforms();
      return reloadVisibleCatalog(state.query);
    }

    async function enqueueSettingsWrite(operation) {
      const previous = settingsWriteChain;
      let release;
      settingsWriteChain = new Promise(resolve => { release = resolve; });
      try {
        await previous;
		return await operation();
      } finally {
        release();
      }
    }

    function saveSettings(next) {
	  return enqueueSettingsWrite(() => writeLibrarySettings(next));
	}

    async function writePreparedTarget(name) {
      const target = String(name || '').trim();
      if (!target) throw createError('INVALID_TARGET', 'Choose a named target to prepare.');
	  const sequence = state.settingsSequence;
      const payload = await request(fetchImpl, '/api/v1/library/settings', {
        method: 'PATCH',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({ prepare_target: target }),
      });
	  if (!applyLibrarySettings(parseLibrarySettings(payload), sequence)) return snapshot();
	  if (sequence === state.settingsSequence) state.settingsSequence += 1;
      return emit();
    }

	function prepareTarget(name) {
	  return enqueueSettingsWrite(() => writePreparedTarget(name));
	}

    async function loadAttract(limit) {
      const size = Number(limit) > 0 ? Number(limit) : 24;
      const settingsSequence = state.settingsSequence;
      const payload = await request(fetchImpl, `/api/v1/library/attract?limit=${encodeURIComponent(String(size))}`);
      const items = payload && Array.isArray(payload.items) ? payload.items : [];
      const idle = boundedAttractIdleSeconds(payload && payload.idle_seconds) || 60;
      if (settingsSequence === state.settingsSequence && idle > 0) state.attractIdleSeconds = idle;
      return Object.freeze({
        idle_seconds: idle,
        items: Object.freeze(items.filter(item => item && typeof item.game_id === 'string').map(item => Object.freeze({
          game_id: item.game_id,
          title: typeof item.title === 'string' ? item.title : '',
          video: optionalArtworkHandle(item.video),
          cover: optionalArtworkHandle(item.cover),
          backdrop: optionalArtworkHandle(item.backdrop),
          marquee: optionalArtworkHandle(item.marquee),
          launchable: item.launchable === true,
        }))),
      });
    }

    async function refreshDetail(gameOrID) {
      const id = typeof gameOrID === 'object' ? gameOrID && gameOrID.id : gameOrID;
      if (!state.selectedLiveGame || state.selectedLiveGame.id !== id) return snapshot();
      const playContext = ensurePlayContext();
      const settle = async followup => {
        if (typeof followup === 'function') await followup();
        await playContext;
        return snapshot();
      };
      const previousIdentity = presentationIdentity(state.selectedLiveGame);
      const selectionRevision = state.selectionRevision;
      const sequence = ++state.detailSequence;
      state.detailState = 'loading';
      state.detailError = null;
      emit();
      try {
        const result = await request(fetchImpl, gameDetailPath(id));
        if (
          sequence !== state.detailSequence
          || selectionRevision !== state.selectionRevision
          || !state.selectedLiveGame
          || state.selectedLiveGame.id !== id
        ) return settle();
        const detail = parseDetail(result, id);
        const identityChanged = !samePresentationIdentity(previousIdentity, presentationIdentity(detail));
        if (identityChanged) {
          state.presentationSequence += 1;
          state.selectedPresentation = null;
          state.metadataError = null;
          state.metadataState = presentationEnabled ? 'metadata_loading' : 'metadata_fallback';
        }
        const view = Object.freeze({
          live: detail,
          presentation: state.selectedPresentation || enrich(detail).presentation,
        });
        if (
          sequence !== state.detailSequence
          || selectionRevision !== state.selectionRevision
          || !state.selectedLiveGame
          || state.selectedLiveGame.id !== id
        ) return settle();
        state.selectedLiveGame = detail;
        state.selectedGameView = view;
        state.detailState = 'populated';
        state.detailError = null;
        emit();
        if (identityChanged && presentationEnabled) return settle(() => refreshPresentation(detail));
        return settle();
      } catch (error) {
        if (
          sequence !== state.detailSequence
          || selectionRevision !== state.selectionRevision
          || !state.selectedLiveGame
          || state.selectedLiveGame.id !== id
        ) return settle();
        state.detailState = 'detail_error';
        state.detailError = errorSnapshot(error, 'The live detail could not be refreshed.');
        emit();
        return settle();
      }
    }

    async function refreshPresentation(gameOrID) {
      const id = typeof gameOrID === 'object' ? gameOrID && gameOrID.id : gameOrID;
      if (!presentationEnabled || !state.selectedLiveGame || state.selectedLiveGame.id !== id) return snapshot();
      const requestedIdentity = presentationIdentity(state.selectedLiveGame);
      const selectionRevision = state.selectionRevision;
      const sequence = ++state.presentationSequence;
      state.metadataState = 'metadata_loading';
      state.metadataError = null;
      emit();
      try {
        const payload = await request(fetchImpl, presentationPath(id));
        if (
          sequence !== state.presentationSequence
          || selectionRevision !== state.selectionRevision
          || !state.selectedLiveGame
          || state.selectedLiveGame.id !== id
          || !samePresentationIdentity(requestedIdentity, presentationIdentity(state.selectedLiveGame))
        ) return snapshot();
        const presentation = parsePresentation(payload, state.selectedLiveGame);
        presentationByID[id] = presentation;
        state.selectedPresentation = presentation;
        state.selectedGameView = Object.freeze({ live: state.selectedLiveGame, presentation });
        const catalogIndex = state.games.findIndex(game => game.id === id);
        if (catalogIndex >= 0) {
          const nextViews = state.gameViews.slice();
          nextViews[catalogIndex] = state.selectedGameView;
          state.gameViews = nextViews;
        }
        state.metadataState = presentation.metadataState;
        state.metadataError = presentation.isFallback && presentation.metadataState === 'fallback_malformed'
          ? { code: 'MALFORMED_RESPONSE', message: 'The local host returned unavailable presentation metadata.', status: 200 }
          : null;
        return emit();
      } catch (error) {
        if (
          sequence !== state.presentationSequence
          || selectionRevision !== state.selectionRevision
          || !state.selectedLiveGame
          || state.selectedLiveGame.id !== id
          || !samePresentationIdentity(requestedIdentity, presentationIdentity(state.selectedLiveGame))
        ) return snapshot();
        const presentation = fallbackPresentation();
        state.selectedPresentation = presentation;
        state.selectedGameView = Object.freeze({ live: state.selectedLiveGame, presentation });
        state.metadataState = 'metadata_fallback';
        state.metadataError = errorSnapshot(error, 'Presentation metadata is unavailable.');
        return emit();
      }
    }

    async function selectGame(gameOrID) {
      const id = typeof gameOrID === 'object' ? gameOrID && gameOrID.id : gameOrID;
      const fresh = state.games.find(game => game.id === id)
        || state.playOptionRows.find(game => game.id === id)
        || (state.selectedLiveGame && Array.isArray(state.selectedLiveGame.variants)
          ? state.selectedLiveGame.variants.find(game => game.id === id)
          : null);
      if (!fresh) return snapshot();
      const index = state.games.findIndex(game => game.id === fresh.id || (fresh.group_key && game.group_key === fresh.group_key));
      resetSelectionState();
      state.selectedLiveGame = fresh;
      state.selectedGameView = index >= 0 ? state.gameViews[index] : Object.freeze({ live: fresh, presentation: enrich(fresh).presentation });
      state.detailState = 'loading';
      stampFocus(fresh);
      emit();
      if (!presentationEnabled) return refreshDetail(id);
      await Promise.all([refreshDetail(id), refreshPresentation(id)]);
      return snapshot();
    }

    function setCatalogFilter(name, value) {
      if (name === 'system') {
        if (state.libraryView === 'home') {
          clearHomePlatformFilter();
          return emit();
        }
        const next = String(value || '').trim();
        state.filters = Object.freeze({ ...state.filters, system: next });
        state.platformQuery = next;
        return reloadVisibleCatalog(state.query);
      }
      if (name === 'region' || name === 'genre' || name === 'year' || name === 'availability') {
        state.filters = Object.freeze({ ...state.filters, [name]: String(value || '').trim() });
        if (state.libraryView === 'home') return setLibraryNav('', '');
        return reloadVisibleCatalog(state.query);
      }
      if (name === 'hide_prerelease' || name === 'hide_hacks') {
        const enabled = value === true || value === '1' || value === 'true';
        state.filters = Object.freeze({ ...state.filters, [name]: enabled });
        if (state.libraryView === 'home') return loadHomeRails();
        return loadCatalog(state.query);
      }
      return snapshot();
    }

    function setCatalogSort(value) {
      if (value === 'recents') return emit();
      state.sort = value === 'year' || value === 'system' || value === 'recently_added' ? value : 'title';
      if (state.libraryView === 'home') return loadHomeRails();
      return loadCatalog(state.query);
    }

    function setCatalogLayout(layout) {
      if (layout !== 'cover' && layout !== 'list') return snapshot();
      if (state.catalogLayout === layout) return snapshot();
      state.catalogLayout = layout;
      stampNav('layout', { layout });
      return emit();
    }

    return Object.freeze({
      getState: snapshot,
      loadCatalog,
      reloadVisibleCatalog,
      searchVisibleCatalog,
      adoptSearchQuery,
      loadMoreCatalog,
      loadPlatforms,
      loadAttract,
      loadSettings,
      refreshConnection,
      saveSettings,
      prepareTarget,
      loadSession,
      ensurePlayContext,
      chooseBackend,
      selectGame,
      refreshDetail,
      refreshPresentation,
      launchSelected,
      stopSession,
      attachInput,
      detachInput,
      keyboardHIDAllowed,
      mouseAllowed,
      sendMouseRelative,
      sendKeyboardHID,
      flushKeyboardHID,
      observeVisibleCovers,
      setCatalogFilter,
      setCatalogSort,
      setCatalogLayout,
      setLibraryNav,
      openHome,
      toggleFavorite,
      createCollection,
      renameCollection,
      deleteCollection,
      toggleCollectionMember,
    });
  }

  const api = Object.freeze({
    createAppController,
  });
  root.FogCastAppController = api;
  if (typeof module !== 'undefined' && module.exports) module.exports = api;
})(globalThis);
