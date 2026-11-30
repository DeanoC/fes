package hostapi

import (
	_ "embed"
	"net/http"
	"strings"
)

//go:embed ui_shell.html
var uiShell string

//go:embed ui.css
var uiStyles string

//go:embed ui_metadata.js
var uiMetadata string

//go:embed ui_app_model.js
var uiAppModel string

//go:embed ui_app_controller.js
var uiAppController string

//go:embed ui_app.js
var uiApp string

//go:embed ui_core_library.js
var uiCoreLibrary string

//go:embed ui_storage.js
var uiStorage string

var uiHTML = assembleUI()

func assembleUI() string {
	assets := map[string]string{
		"{{FOGCAST_STYLES}}":       "<style>" + uiStyles + "</style>",
		"{{FOGCAST_METADATA}}":     "<script>" + uiMetadata + "</script>",
		"{{FOGCAST_STORAGE}}":      "<script>" + uiStorage + "</script>",
		"{{FOGCAST_CORE_LIBRARY}}": "<script>" + uiCoreLibrary + "</script>",
		"{{FOGCAST_APP}}":          "<script>globalThis.FogCastPresentationEnabled = true;globalThis.FogCastPrefetchVisibleCovers = true;globalThis.FogCastConnectionPollingEnabled = true;</script><script>" + uiAppModel + "</script><script>" + uiAppController + "</script><script>" + uiApp + "</script>",
	}
	result := uiShell
	for placeholder, asset := range assets {
		if strings.Count(result, placeholder) != 1 {
			panic("hostapi: UI asset placeholder must occur exactly once: " + placeholder)
		}
		result = strings.Replace(result, placeholder, asset, 1)
	}
	return result
}

func UIHTMLForTest() string { return uiHTML }

func UIHandler() http.Handler {
	return http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		w.Header().Set("Content-Type", "text/html; charset=utf-8")
		w.Header().Set("Cache-Control", "no-store")
		_, _ = w.Write([]byte(uiHTML))
	})
}
