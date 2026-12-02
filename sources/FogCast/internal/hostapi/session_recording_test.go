package hostapi

import (
	"bytes"
	"context"
	"encoding/binary"
	"errors"
	"hash/crc32"
	"net"
	"os"
	"os/exec"
	"path/filepath"
	"strings"
	"testing"
	"time"

	"github.com/DeanoC/FogCast/protocol"
)

func recordingFixture(footer bool) []byte {
	var stream bytes.Buffer
	add := func(kind string, w, h uint16, seq, ticks uint64) {
		stream.WriteString(kind)
		for _, n := range []uint16{w, h} {
			binary.Write(&stream, binary.LittleEndian, n)
		}
		binary.Write(&stream, binary.LittleEndian, seq)
		binary.Write(&stream, binary.LittleEndian, ticks)
	}
	ns := func(ticks uint64) uint64 { return ticks * 1_000_000_000 / 61_440_000 }
	pixels := make([]byte, 320*400*4)
	for i := uint64(0); i < 3; i++ {
		add("FVC2", 320, 400, i+1, ns(61_440_000+i*882769920/1007))
		binary.Write(&stream, binary.LittleEndian, crc32.ChecksumIEEE(pixels))
		stream.Write(pixels)
	}
	for i := uint64(0); i < 9; i++ {
		add("FAC1", 256, 0, i+1, ns(61_440_000+i*327680))
		stream.Write(make([]byte, 512))
	}
	if footer {
		add("FVE1", 0, 0, 3, 9)
	}
	return stream.Bytes()
}

// Exercise the actual TCP prefix, independent terminal receipt, repository
// encoder, and file publication together. A record-aligned truncation still
// contains valid video and PCM and must fail even with a successful receipt.
func TestNativeRecordingPublication(t *testing.T) {
	encoder, err := filepath.Abs("../../../../scripts/pc386_native_capture.py")
	if err != nil {
		t.Fatal(err)
	}
	if _, err := os.Stat(encoder); err != nil {
		t.Skip("FES encoder not present")
	}
	for _, tool := range []string{"ffmpeg", "python3"} {
		if _, err := exec.LookPath(tool); err != nil {
			t.Skip(tool + " unavailable")
		}
	}
	for _, tc := range []struct {
		name, state     string
		footer, success bool
		stopReply       string
	}{
		{"complete", "complete", true, true, ""}, {"record-aligned truncation", "complete", false, false, ""},
		{"failed producer", "failed", true, false, ""}, {"failed stop before EOF", "complete", true, false, "failed"},
		{"lost stop reply before EOF", "complete", true, false, "lost"},
	} {
		t.Run(tc.name, func(t *testing.T) {
			dir := t.TempDir()
			work, err := os.MkdirTemp(dir, ".work")
			if err != nil {
				t.Fatal(err)
			}
			raw, err := os.Create(filepath.Join(work, "raw"))
			if err != nil {
				t.Fatal(err)
			}
			peer := net.ParseIP("127.0.0.1")
			l, err := net.ListenTCP("tcp4", &net.TCPAddr{IP: peer})
			if err != nil {
				t.Fatal(err)
			}
			id, ticket := strings.Repeat("a", 64), strings.Repeat("f", 64)
			r := &hostRecording{result: recordingResult{State: "recording", ID: id}, request: protocol.NativeCaptureRequest{CaptureID: id}}
			lostReply := errors.New("stop response lost")
			abortStarted := make(chan struct{}, 1)
			abortWait, releaseAbort := context.WithCancel(context.Background())
			defer releaseAbort()
			r.control = func(ctx context.Context, req protocol.NativeCaptureRequest) (protocol.NativeCaptureResult, error) {
				v := protocol.NativeCaptureResult{CaptureID: req.CaptureID, CaptureState: tc.state}
				if tc.stopReply == "lost" {
					switch req.Action {
					case "stop":
						return protocol.NativeCaptureResult{}, lostReply
					case "abort":
						abortStarted <- struct{}{}
						select {
						case <-abortWait.Done():
						case <-ctx.Done():
							t.Error("recording status blocked behind best-effort abort")
						}
					}
				}
				if tc.state == "failed" || (tc.stopReply == "failed" && req.Action == "stop") {
					v.CaptureState = "failed"
					v.CaptureError = "reader exited 1"
				}
				return v, nil
			}
			m := &recordingManager{dir: dir, encoder: encoder, current: r}
			completed := make(chan struct{})
			go func() { m.finish(r, work, l, peer, ticket, raw); close(completed) }()
			if tc.stopReply != "" {
				for _, action := range []string{"stop", "status"} {
					result, err := m.currentAction(context.Background(), r.session, r.binding, id, action)
					if tc.stopReply == "lost" && action == "stop" {
						if !errors.Is(err, lostReply) {
							t.Fatalf("lost stop reply = %v", err)
						}
						continue
					}
					if err != nil || result.State != "failed" || result.Error == "" || result.ID != id || result.File != "" {
						t.Fatalf("immediate %s = %+v, %v", action, result, err)
					}
				}
				// The same Start is idempotent during the old spool cleanup.
				result, err := m.start(context.Background(), r.session, r.binding, "", nil)
				if err != nil || result.State != "failed" || result.ID != id {
					t.Fatalf("repeated start = %+v, %v", result, err)
				}
			}
			if tc.stopReply == "lost" {
				select {
				case <-abortStarted:
				case <-time.After(time.Second):
					t.Fatal("lost stop reply did not abort its bound capture")
				}
				// The target processed Stop before the response was lost; let the
				// delayed Abort finish after clients could already observe failure.
				releaseAbort()
			}
			for _, prefix := range []string{strings.Repeat("e", 64), ticket} {
				conn, err := net.Dial("tcp4", l.Addr().String())
				if err != nil {
					t.Fatal(err)
				}
				data := []byte(prefix + "\n")
				if prefix == ticket {
					data = append(data, recordingFixture(tc.footer)...)
				}
				if _, err := conn.Write(data); err != nil {
					t.Fatal(err)
				}
				conn.Close()
			}
			<-completed
			entries, err := os.ReadDir(dir)
			if err != nil {
				t.Fatal(err)
			}
			if tc.success {
				if len(entries) != 1 || r.result.State != "complete" || entries[0].Name() != r.result.File {
					t.Fatalf("%+v, entries=%v", r.result, entries)
				}
			} else if len(entries) != 0 || r.result.State != "failed" || r.result.Error == "" {
				t.Fatalf("%+v, entries=%v", r.result, entries)
			}
		})
	}
}

func TestRecordingStaleStop(t *testing.T) {
	b := protocol.DevelopmentMediaBinding{Target: "kit", PackageID: strings.Repeat("6", 64), Generation: 8}
	r := &hostRecording{session: "current", binding: b, result: recordingResult{ID: "current-capture", State: "recording"}}
	m := recordingManager{current: r}
	for _, item := range []struct {
		session, id string
		generation  uint64
	}{{"other", "current-capture", 8}, {"current", "old-capture", 8}, {"current", "current-capture", 7}} {
		wrong := b
		wrong.Generation = item.generation
		if _, err := m.currentAction(context.Background(), item.session, wrong, item.id, "stop"); err == nil {
			t.Fatal("accepted stale stop")
		}
	}
}
