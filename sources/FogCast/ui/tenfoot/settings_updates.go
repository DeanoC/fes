package tenfoot

import (
	"context"
	"encoding/hex"
	"fmt"
	"net/url"
	"path/filepath"
	"strings"
	"time"

	"github.com/DeanoC/FogCast/ui/rooms"
	"github.com/DeanoC/FogCast/ui/shared"
	"github.com/DeanoC/FogCast/ui/theme"
)

const (
	themeRevertDuration    = 10 * time.Second
	catalogSourceRowPrefix = "catalog-source-"
)

func (a *App) clockNowLocked() time.Time {
	if a != nil && !a.lastTickAt.IsZero() {
		return a.lastTickAt
	}
	return time.Now()
}

func isActiveCatalogJobPhase(phase string) bool {
	switch strings.ToLower(strings.TrimSpace(phase)) {
	case "queued", "downloading", "verifying", "wrapping", "installing":
		return true
	default:
		return false
	}
}

type bulkUpdateTarget struct {
	kind     string
	sourceID string
	targetID string
}

func activeUpdateTargetsFromSnap(snap rooms.CatalogSnapshot) (map[string]struct{}, int) {
	activeTargets := make(map[string]struct{})
	activeCount := 0
	for _, j := range snap.Jobs {
		if !isActiveCatalogJobPhase(j.Phase) {
			continue
		}
		activeCount++
		kind := strings.ToLower(strings.TrimSpace(j.Kind))
		target := strings.TrimSpace(j.TargetID)
		if kind != "" && target != "" {
			activeTargets[kind+":"+target] = struct{}{}
		}
	}
	return activeTargets, activeCount
}

func collectBulkUpdateTargets(snap rooms.CatalogSnapshot) ([]bulkUpdateTarget, int) {
	seen, activeCount := activeUpdateTargetsFromSnap(snap)
	if seen == nil {
		seen = make(map[string]struct{})
	}
	// If any enabled feed failed without cache, cross-source ambiguity cannot be
	// checked safely against that feed's items, so block bulk resolution.
	if errCount, _ := snapshotSourceErrors(snap); errCount > 0 {
		return nil, activeCount
	}
	allSources := make(map[string]map[string]struct{})
	upToDate := make(map[string]bool)
	recordInstalled := func(kind, sourceID, targetID string, updateAvail bool) {
		key := kind + ":" + strings.TrimSpace(targetID)
		srcs := allSources[key]
		if srcs == nil {
			srcs = make(map[string]struct{})
			allSources[key] = srcs
		}
		srcs[strings.TrimSpace(sourceID)] = struct{}{}
		if !updateAvail {
			upToDate[key] = true
		}
	}
	for _, c := range snap.Cores {
		if c.Installed {
			recordInstalled("core", c.SourceID, c.CoreID, c.UpdateAvailable)
		}
	}
	for _, rm := range snap.Rooms {
		if rm.Installed {
			recordInstalled("room", rm.SourceID, rm.ID, rm.UpdateAvailable)
		}
	}
	for _, th := range snap.Themes {
		if th.Installed {
			recordInstalled("theme", th.SourceID, th.ID, th.UpdateAvailable)
		}
	}

	var targets []bulkUpdateTarget
	addTarget := func(kind, sourceID, targetID string) {
		key := kind + ":" + strings.TrimSpace(targetID)
		if _, dup := seen[key]; dup {
			return
		}
		// Exclude targets already matching an enabled feed or published by
		// multiple feeds so bulk updates cannot alternate or cross-downgrade.
		if upToDate[key] || len(allSources[key]) != 1 {
			return
		}
		seen[key] = struct{}{}
		targets = append(targets, bulkUpdateTarget{kind: kind, sourceID: sourceID, targetID: targetID})
	}
	for _, c := range snap.Cores {
		if c.Installed && c.UpdateAvailable && c.Status == "ready" {
			addTarget("core", c.SourceID, c.CoreID)
		}
	}
	for _, rm := range snap.Rooms {
		if rm.Installed && rm.UpdateAvailable {
			addTarget("room", rm.SourceID, rm.ID)
		}
	}
	for _, th := range snap.Themes {
		if th.Installed && th.UpdateAvailable {
			addTarget("theme", th.SourceID, th.ID)
		}
	}
	return targets, activeCount
}

func (a *App) updatesCountsLocked() (cores, roomsCount, themes, activeJobs int) {
	if a == nil || !a.updatesHaveSnap {
		return 0, 0, 0, 0
	}
	targets, activeCount := collectBulkUpdateTargets(a.updatesSnap)
	for _, target := range targets {
		switch target.kind {
		case "core":
			cores++
		case "room":
			roomsCount++
		case "theme":
			themes++
		}
	}
	return cores, roomsCount, themes, activeCount
}

func (a *App) refreshSettingsUpdatesLocked(force bool) {
	if a == nil || a.catalogSvc == nil {
		return
	}
	a.updatesGen++
	gen := a.updatesGen
	svc := a.catalogSvc
	done := make(chan struct{})
	a.updatesLoading = true
	a.updatesRefreshDone = done
	a.updatesErr = ""
	ctx := a.ctx
	if ctx == nil {
		ctx = context.Background()
	}
	go func() {
		snap, err := svc.Snapshot(ctx, force)
		a.mu.Lock()
		defer func() {
			close(done)
			a.mu.Unlock()
		}()
		if gen != a.updatesGen {
			return
		}
		a.updatesLoading = false
		if err != nil {
			a.updatesErr = err.Error()
			return
		}
		a.updatesSnap = snap
		a.updatesHaveSnap = true
		a.updatesErr = ""
	}()
}

func (a *App) updateAllCompatibleLocked() {
	if a == nil || a.catalogSvc == nil || a.updatesBulkBusy {
		return
	}
	if !a.updatesHaveSnap && !a.updatesLoading {
		a.refreshSettingsUpdatesLocked(true)
		a.settingsStatus = "Checking for updates..."
		a.status = a.settingsStatus
		return
	}
	preTargets, preActive := collectBulkUpdateTargets(a.updatesSnap)
	preErrCount := 0
	if a.updatesHaveSnap {
		preErrCount, _ = snapshotSourceErrors(a.updatesSnap)
	}
	if a.updatesHaveSnap && !a.updatesLoading && len(preTargets) == 0 && preErrCount == 0 {
		if preActive > 0 {
			a.settingsStatus = fmt.Sprintf("Updates already in progress (%d active)", preActive)
			a.status = a.settingsStatus
			a.refreshSettingsUpdatesLocked(false)
			return
		}
		a.refreshSettingsUpdatesLocked(true)
		a.settingsStatus = "Checking for updates..."
		a.status = a.settingsStatus
		return
	}
	a.updatesBulkBusy = true
	a.settingsBusy = true
	if !a.updatesLoading && len(preTargets) > 0 {
		a.settingsStatus = fmt.Sprintf("Queueing %d updates...", len(preTargets))
	} else {
		a.settingsStatus = "Checking for updates..."
	}
	a.status = a.settingsStatus
	svc := a.catalogSvc
	ctx := a.ctx
	if ctx == nil {
		ctx = context.Background()
	}
	go func() {
		// Wait for any in-flight catalog refresh to complete first so we never
		// read an outdated index or clobber a forced network refresh.
		a.mu.Lock()
		for a.updatesLoading && a.updatesRefreshDone != nil {
			waitCh := a.updatesRefreshDone
			a.mu.Unlock()
			select {
			case <-waitCh:
			case <-ctx.Done():
				a.mu.Lock()
				a.updatesBulkBusy = false
				a.settingsBusy = false
				a.settingsStatus = ctx.Err().Error()
				a.status = a.settingsStatus
				a.mu.Unlock()
				return
			}
			a.mu.Lock()
		}
		baseSnap := a.updatesSnap
		haveSnap := a.updatesHaveSnap
		refreshErr := a.updatesErr
		gen := a.updatesGen
		a.mu.Unlock()

		if !haveSnap && refreshErr != "" {
			a.mu.Lock()
			a.updatesBulkBusy = false
			a.settingsBusy = false
			a.settingsStatus = refreshErr
			a.status = a.settingsStatus
			a.mu.Unlock()
			return
		}

		forceRetry := false
		if haveSnap {
			errAfterWait, _ := snapshotSourceErrors(baseSnap)
			forceRetry = errAfterWait > 0
		}
		// Consult live active jobs on top of the freshly refreshed catalog (force-retrying
		// if a prior or non-forced refresh still reports a source error).
		fresh, snapErr := svc.Snapshot(ctx, forceRetry)
		targetSnap := baseSnap
		if snapErr == nil {
			targetSnap = fresh
		} else if !haveSnap {
			a.mu.Lock()
			a.updatesBulkBusy = false
			a.settingsBusy = false
			a.settingsStatus = snapErr.Error()
			a.status = a.settingsStatus
			a.mu.Unlock()
			return
		}
		targets, activeCount := collectBulkUpdateTargets(targetSnap)
		if len(targets) == 0 {
			a.mu.Lock()
			a.updatesBulkBusy = false
			a.settingsBusy = false
			if snapErr == nil && !a.updatesLoading && a.updatesGen == gen {
				a.updatesSnap = fresh
				a.updatesHaveSnap = true
				a.updatesErr = ""
			}
			if errCount, firstErr := snapshotSourceErrors(targetSnap); errCount > 0 {
				a.settingsStatus = "Catalog check failed: " + firstErr
			} else if activeCount > 0 {
				a.settingsStatus = fmt.Sprintf("Updates already in progress (%d active)", activeCount)
			} else {
				a.settingsStatus = "All compatible items up to date"
			}
			a.status = a.settingsStatus
			a.mu.Unlock()
			return
		}
		queued := 0
		failed := 0
		var created []rooms.CatalogJobItem
		for _, target := range targets {
			var (
				job rooms.CatalogJobItem
				err error
			)
			switch target.kind {
			case "core":
				job, err = svc.InstallCore(ctx, target.sourceID, target.targetID)
			case "room":
				job, err = svc.InstallRoom(ctx, target.sourceID, target.targetID)
			case "theme":
				job, err = svc.InstallTheme(ctx, target.sourceID, target.targetID)
			}
			if err != nil {
				failed++
			} else {
				queued++
				if job.ID != "" {
					created = append(created, job)
				}
			}
		}
		a.mu.Lock()
		a.updatesBulkBusy = false
		a.settingsBusy = false
		if snapErr == nil && !a.updatesLoading && a.updatesGen == gen {
			a.updatesSnap = fresh
			a.updatesHaveSnap = true
			a.updatesErr = ""
		}
		if len(created) > 0 {
			haveJob := make(map[string]struct{}, len(a.updatesSnap.Jobs))
			for _, existing := range a.updatesSnap.Jobs {
				haveJob[existing.ID] = struct{}{}
			}
			for _, j := range created {
				if _, ok := haveJob[j.ID]; !ok {
					haveJob[j.ID] = struct{}{}
					a.updatesSnap.Jobs = append(a.updatesSnap.Jobs, j)
				}
			}
			a.updatesHaveSnap = true
		}
		switch {
		case failed > 0 && queued == 0:
			a.settingsStatus = fmt.Sprintf("Failed to queue %d updates", failed)
		case failed > 0:
			a.settingsStatus = fmt.Sprintf("Queued %d updates (%d failed)", queued, failed)
		default:
			a.settingsStatus = fmt.Sprintf("Queued %d updates", queued)
		}
		a.status = a.settingsStatus
		if !a.updatesLoading && a.updatesGen == gen {
			a.refreshSettingsUpdatesLocked(false)
		}
		a.mu.Unlock()
	}()
}

func snapshotSourceErrors(snap rooms.CatalogSnapshot) (int, string) {
	count := 0
	first := ""
	for _, src := range snap.Sources {
		if msg := strings.TrimSpace(src.Error); msg != "" {
			count++
			if first == "" {
				first = msg
			}
		}
	}
	return count, first
}

func (a *App) settingsUpdatesSectionSummaryLocked() string {
	cores, roomsCount, themes, active := a.updatesCountsLocked()
	total := cores + roomsCount + themes
	channel := a.settingsUpdateChannelValueLocked()
	if total > 0 {
		if total == 1 {
			return "1 update available  ·  " + channel
		}
		return fmt.Sprintf("%d updates available  ·  %s", total, channel)
	}
	if active > 0 {
		return fmt.Sprintf("Updating (%d active)  ·  %s", active, channel)
	}
	if a.updatesHaveSnap {
		if errCount, _ := snapshotSourceErrors(a.updatesSnap); errCount > 0 {
			return "Check failed  ·  " + channel
		}
	}
	return "Get More, cores, channel"
}

func (a *App) settingsUpdateAllValueLocked() string {
	if a.updatesBulkBusy {
		return "Queueing updates..."
	}
	if a.updatesLoading && !a.updatesHaveSnap {
		return "Checking catalog..."
	}
	if a.updatesErr != "" && !a.updatesHaveSnap {
		return "Select to retry check"
	}
	cores, roomsCount, themes, active := a.updatesCountsLocked()
	total := cores + roomsCount + themes
	errCount := 0
	if a.updatesHaveSnap {
		errCount, _ = snapshotSourceErrors(a.updatesSnap)
	}
	if total > 0 {
		if total == 1 {
			return "1 update ready  ·  Select to install"
		}
		return fmt.Sprintf("%d updates ready  ·  Select to install", total)
	}
	if active > 0 {
		return fmt.Sprintf("%d active downloads  ·  Select to refresh", active)
	}
	if a.updatesHaveSnap {
		if errCount > 0 {
			return "Catalog check failed  ·  Select to retry"
		}
		return "Up to date  ·  Select to check again"
	}
	return "Select to check for updates"
}

func (a *App) settingsUpdatesSystemsValueLocked() string {
	cores, _, _, _ := a.updatesCountsLocked()
	base := "Install cores and add games"
	if cores == 1 {
		return base + "  ·  1 update"
	}
	if cores > 1 {
		return fmt.Sprintf("%s  ·  %d updates", base, cores)
	}
	return base
}

func (a *App) settingsUpdatesRoomsValueLocked() string {
	base := fmt.Sprintf("%d installed", a.publicRoomCountLocked())
	_, roomsCount, _, _ := a.updatesCountsLocked()
	if roomsCount == 1 {
		return base + "  ·  1 update"
	}
	if roomsCount > 1 {
		return fmt.Sprintf("%s  ·  %d updates", base, roomsCount)
	}
	return base
}

func (a *App) settingsUpdatesThemesValueLocked() string {
	base := a.settingsThemesSummaryLocked()
	_, _, themes, _ := a.updatesCountsLocked()
	if themes == 1 {
		return base + "  ·  1 update"
	}
	if themes > 1 {
		return fmt.Sprintf("%s  ·  %d updates", base, themes)
	}
	return base
}

func (a *App) settingsCatalogSourcesSummaryLocked() string {
	if a.catalogSourcesSvc == nil {
		return "Unavailable"
	}
	sources := a.catalogSourcesSvc.ListSources()
	enabled := 0
	for _, s := range sources {
		if s.Enabled {
			enabled++
		}
	}
	disabled := len(sources) - enabled
	if disabled > 0 {
		return fmt.Sprintf("%d enabled  ·  %d disabled", enabled, disabled)
	}
	if enabled == 1 {
		return "1 enabled"
	}
	return fmt.Sprintf("%d enabled", enabled)
}

func (a *App) settingsCatalogSourcesRowsLocked() []SettingsRow {
	var rows []SettingsRow
	if a.catalogSourcesSvc != nil {
		for _, src := range a.catalogSourcesSvc.ListSources() {
			rowID := catalogSourceRowPrefix + src.ID
			label := strings.TrimSpace(src.Label)
			if label == "" {
				label = src.ID
			}
			state := "Enabled"
			if !src.Enabled {
				state = "Disabled"
			}
			var val string
			switch {
			case a.settingsConfirm == rowID:
				val = "A again to remove"
			case src.Official:
				val = "Official  ·  " + state
			case src.Error != "":
				val = state + "  ·  " + src.Error
			case strings.TrimSpace(src.BaseURL) != "":
				val = state + "  ·  " + src.BaseURL
			default:
				val = state
			}
			rows = append(rows, SettingsRow{ID: rowID, Label: label, Value: val})
		}
	}
	rows = append(rows, SettingsRow{
		ID:    "add-catalog-source",
		Label: "Add catalog source",
		Value: "URL + Ed25519 public key",
	})
	return rows
}

func parseCatalogSourceRowID(id string) (string, bool) {
	return strings.CutPrefix(id, catalogSourceRowPrefix)
}

func (a *App) findCatalogSourceLocked(id string) (CatalogSourceInfo, bool) {
	if a.catalogSourcesSvc == nil {
		return CatalogSourceInfo{}, false
	}
	for _, src := range a.catalogSourcesSvc.ListSources() {
		if src.ID == id {
			return src, true
		}
	}
	return CatalogSourceInfo{}, false
}

func (a *App) handleCatalogSourceRowLocked(cmd Command, rowID, sourceID string) {
	src, ok := a.findCatalogSourceLocked(sourceID)
	if !ok {
		a.settingsStatus = "catalog source not found"
		a.status = a.settingsStatus
		return
	}
	switch cmd {
	case CmdDetails, CmdSortCycle:
		if src.Official {
			a.settingsConfirm = ""
			a.settingsStatus = "Official source cannot be removed"
			a.status = a.settingsStatus
			return
		}
		if a.settingsConfirm != rowID {
			a.settingsConfirm = rowID
			a.settingsStatus = "Select or Details again to remove " + sourceID
			a.status = a.settingsStatus
			return
		}
		a.removeCatalogSourceLocked(sourceID)
	case CmdSelect:
		if !src.Official && a.settingsConfirm == rowID {
			a.removeCatalogSourceLocked(sourceID)
			return
		}
		a.settingsConfirm = ""
		a.toggleCatalogSourceEnabledLocked(src)
	case CmdLeft, CmdRight:
		a.settingsConfirm = ""
		a.toggleCatalogSourceEnabledLocked(src)
	}
}

func (a *App) toggleCatalogSourceEnabledLocked(src CatalogSourceInfo) {
	if a.catalogSourcesSvc == nil {
		return
	}
	next := !src.Enabled
	if err := a.catalogSourcesSvc.SetSourceEnabled(src.ID, next); err != nil {
		a.settingsStatus = err.Error()
		a.status = a.settingsStatus
		return
	}
	label := strings.TrimSpace(src.Label)
	if label == "" {
		label = src.ID
	}
	if next {
		a.settingsStatus = "Enabled " + label
	} else {
		a.settingsStatus = "Disabled " + label
	}
	a.status = a.settingsStatus
	a.refreshSettingsUpdatesLocked(true)
}

func (a *App) removeCatalogSourceLocked(sourceID string) {
	if a.catalogSourcesSvc == nil {
		return
	}
	a.settingsConfirm = ""
	if err := a.catalogSourcesSvc.RemoveSource(sourceID); err != nil {
		a.settingsStatus = err.Error()
		a.status = a.settingsStatus
		return
	}
	a.settingsStatus = "Removed " + sourceID
	a.status = a.settingsStatus
	a.clampSettingsIndexLocked()
	a.refreshSettingsUpdatesLocked(true)
}

func (a *App) startAddCatalogSourceWizardLocked() {
	if a.catalogSourcesSvc == nil {
		a.settingsStatus = "catalog sources unavailable"
		a.status = a.settingsStatus
		return
	}
	a.catalogSourceDraftLabel = ""
	a.catalogSourceDraftURL = ""
	a.openSettingsTextOSKLocked(settingsOSKCatalogSourceLabel, "")
}

func (a *App) openSettingsTextOSKLocked(kind settingsOSKKind, initial string) {
	a.settingsOSKKind = kind
	a.settingsOSKIndex = 0
	a.settingsOSKIsAdd = true
	a.settingsOSKField = shared.TextField{Buffer: initial}
	a.settingsOSKField.OSK.Reset()
	if kind == settingsOSKCatalogSourceURL || kind == settingsOSKCatalogSourceKey {
		a.settingsOSKField.OSK.CyclePage(1)
	}
	a.settingsStatus = ""
}

func (a *App) submitCatalogSourceLabelOSKLocked() {
	label := strings.TrimSpace(a.settingsOSKField.Buffer)
	if label == "" {
		a.settingsStatus = "catalog source name is required"
		a.status = a.settingsStatus
		return
	}
	a.catalogSourceDraftLabel = label
	a.openSettingsTextOSKLocked(settingsOSKCatalogSourceURL, a.catalogSourceDraftURL)
}

func (a *App) submitCatalogSourceURLOSKLocked() {
	rawURL := strings.TrimSpace(a.settingsOSKField.Buffer)
	if rawURL == "" {
		a.settingsStatus = "catalog source URL is required"
		a.status = a.settingsStatus
		return
	}
	if strings.HasPrefix(rawURL, "https://") {
		if parsed, err := url.Parse(rawURL); err != nil || parsed.Host == "" {
			a.settingsStatus = "catalog source URL must be a valid https:// URL or absolute directory"
			a.status = a.settingsStatus
			return
		}
	} else if !filepath.IsAbs(rawURL) {
		a.settingsStatus = "catalog source URL must be https:// or an absolute directory"
		a.status = a.settingsStatus
		return
	}
	a.catalogSourceDraftURL = rawURL
	a.openSettingsTextOSKLocked(settingsOSKCatalogSourceKey, "")
}

func (a *App) submitCatalogSourceKeyOSKLocked() {
	if a.catalogSourcesSvc == nil {
		a.clearCatalogSourceDraftLocked()
		a.closeSettingsOSKLocked()
		return
	}
	keyHex := strings.ToLower(strings.TrimSpace(a.settingsOSKField.Buffer))
	rawKey, err := hex.DecodeString(keyHex)
	if err != nil || len(rawKey) != 32 {
		a.settingsStatus = "Ed25519 public key must be 64 hex characters"
		a.status = a.settingsStatus
		return
	}
	label := strings.TrimSpace(a.catalogSourceDraftLabel)
	baseURL := strings.TrimSpace(a.catalogSourceDraftURL)
	id := nextCatalogSourceID(label, a.catalogSourcesSvc.ListSources())
	if err := a.catalogSourcesSvc.AddSource(CatalogSourceInfo{
		ID:           id,
		Label:        label,
		BaseURL:      baseURL,
		Channel:      normalizeUpdateChannel(a.updateChannel),
		PublicKeyHex: keyHex,
		Official:     false,
		Enabled:      true,
	}); err != nil {
		a.settingsStatus = err.Error()
		a.status = a.settingsStatus
		return
	}
	a.clearCatalogSourceDraftLocked()
	a.closeSettingsOSKLocked()
	a.focusSettingsRowLocked(catalogSourceRowPrefix + id)
	a.settingsStatus = "Added " + label
	a.status = a.settingsStatus
	a.refreshSettingsUpdatesLocked(true)
}

func (a *App) clearCatalogSourceDraftLocked() {
	a.catalogSourceDraftLabel = ""
	a.catalogSourceDraftURL = ""
}

func nextCatalogSourceID(label string, existing []CatalogSourceInfo) string {
	var b strings.Builder
	prevDot := false
	for _, r := range strings.ToLower(strings.TrimSpace(label)) {
		switch {
		case (r >= 'a' && r <= 'z') || (r >= '0' && r <= '9'):
			b.WriteRune(r)
			prevDot = false
		case r == '.' || r == '-' || r == '_' || r == ' ':
			if b.Len() > 0 && !prevDot {
				if r == ' ' {
					b.WriteByte('-')
				} else {
					b.WriteRune(r)
				}
				prevDot = true
			}
		}
		if b.Len() >= 48 {
			break
		}
	}
	base := strings.Trim(b.String(), ".-_")
	if base == "" || base == "org.fes.official" {
		base = "custom"
	}
	used := make(map[string]struct{}, len(existing)+1)
	used["org.fes.official"] = struct{}{}
	for _, src := range existing {
		used[strings.ToLower(strings.TrimSpace(src.ID))] = struct{}{}
	}
	if _, ok := used[base]; !ok {
		return base
	}
	for n := 2; ; n++ {
		cand := fmt.Sprintf("%s-%d", base, n)
		if _, ok := used[cand]; !ok {
			return cand
		}
	}
}

func (a *App) applyThemePreviewLocked(th theme.Theme, spec string, now time.Time) {
	if a == nil {
		return
	}
	if !a.themeRevertActive {
		a.themeRevertPrevTheme = a.theme.Complete()
		prevSpec := strings.TrimSpace(a.themeSpec)
		if prevSpec == "" {
			prevSpec = strings.TrimSpace(a.themeRevertPrevTheme.Name)
		}
		if prevSpec == "" {
			prevSpec = theme.NameDefault
		}
		a.themeRevertPrevSpec = prevSpec
	}
	a.theme = th.Complete()
	a.themeSpec = spec
	if !strings.EqualFold(strings.TrimSpace(spec), strings.TrimSpace(a.themeRevertPrevSpec)) {
		a.themeRevertActive = true
		a.themeRevertDeadline = now.Add(themeRevertDuration)
		a.status = fmt.Sprintf("Theme %s · A keep / B revert (%ds)", a.settingsThemeBaseNameLocked(), int(themeRevertDuration/time.Second))
	} else {
		a.themeRevertActive = false
		a.themeRevertDeadline = time.Time{}
		a.status = "theme " + a.settingsThemeBaseNameLocked()
	}
	if a.room != nil && a.roomsIndex != nil {
		a.openRoomLocked(a.room.ID())
	}
}

func (a *App) confirmThemeLocked() {
	if a == nil || !a.themeRevertActive {
		return
	}
	a.themeRevertActive = false
	a.themeRevertDeadline = time.Time{}
	a.persistPrefsLocked("theme")
	name := a.settingsThemeBaseNameLocked()
	a.settingsStatus = "Theme confirmed: " + name
	a.status = "theme " + name
}

func (a *App) revertThemeLocked() {
	if a == nil || !a.themeRevertActive {
		return
	}
	a.theme = a.themeRevertPrevTheme.Complete()
	a.themeSpec = a.themeRevertPrevSpec
	a.themeRevertActive = false
	a.themeRevertDeadline = time.Time{}
	name := a.settingsThemeBaseNameLocked()
	a.settingsStatus = "Theme reverted to " + name
	a.status = "Theme reverted to " + name
	if a.room != nil && a.roomsIndex != nil {
		a.openRoomLocked(a.room.ID())
	}
}

func (a *App) tickThemeRevertLocked(now time.Time) {
	if a != nil && a.themeRevertActive && !now.Before(a.themeRevertDeadline) {
		a.revertThemeLocked()
	}
}

func (a *App) themeRevertRemainingSecondsLocked(now time.Time) int {
	if a == nil || !a.themeRevertActive {
		return 0
	}
	rem := a.themeRevertDeadline.Sub(now)
	if rem <= 0 {
		return 0
	}
	secs := int((rem + time.Second - 1) / time.Second)
	if secs < 1 {
		secs = 1
	}
	return secs
}
