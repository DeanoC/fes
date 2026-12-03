package hostapi

import (
	"bufio"
	"context"
	"crypto/subtle"
	"errors"
	"io"
	"net"
	"os"
	"time"
)

// DE10 sends the stream back over the same private IPv4 LAN as its agent RPC.
func recordingListener(ctx context.Context, target string) (*net.TCPListener, net.IP, error) {
	ips, err := net.DefaultResolver.LookupIP(ctx, "ip4", target)
	if err != nil {
		return nil, nil, err
	}
	for _, ip := range ips {
		if !ip.IsPrivate() {
			continue
		}
		route, err := net.DialUDP("udp4", nil, &net.UDPAddr{IP: ip, Port: 9})
		if err != nil {
			continue
		}
		local := route.LocalAddr().(*net.UDPAddr).IP
		route.Close()
		if !local.IsPrivate() {
			continue
		}
		l, err := net.ListenTCP("tcp4", &net.TCPAddr{IP: local})
		return l, ip, err
	}
	return nil, nil, errors.New("target has no private IPv4 route")
}

func receiveRecording(listener *net.TCPListener, peer net.IP, ticket string, raw *os.File) error {
	defer listener.Close()
	deadline := time.Now().Add(15 * time.Second)
	if err := listener.SetDeadline(deadline); err != nil {
		return err
	}
	for {
		conn, err := listener.AcceptTCP()
		if err != nil {
			return err
		}
		if !peer.Equal(conn.RemoteAddr().(*net.TCPAddr).IP) {
			conn.Close()
			continue
		}
		conn.SetReadDeadline(minTime(time.Now().Add(2*time.Second), deadline))
		buffered := bufio.NewReaderSize(conn, 64<<10)
		proof := make([]byte, 65)
		_, err = io.ReadFull(buffered, proof)
		if err != nil || subtle.ConstantTimeCompare(proof, []byte(ticket+"\n")) != 1 {
			conn.Close()
			continue
		}
		listener.Close()
		defer conn.Close()
		end := time.Now().Add(1815 * time.Second)
		return spoolRecording(buffered, raw, 65_500_000_000, func() error {
			return conn.SetReadDeadline(minTime(time.Now().Add(12*time.Second), end))
		})
	}
}

func minTime(a, b time.Time) time.Time {
	if a.Before(b) {
		return a
	}
	return b
}

// While the disk writer flushes, continue receiving into at most 256 MiB.
// Reuse buffers; small reads from TCP must not reserve a MiB for each packet.
func spoolRecording(src io.Reader, dst io.Writer, limit int64, deadline func() error) error {
	const chunkSize = 256 << 10
	const chunks = 1024
	pending := make(chan []byte, chunks)
	free := make(chan []byte, chunks)
	writerDone := make(chan struct{})
	var writeErr error
	go func() {
		defer close(writerDone)
		for block := range pending {
			n, e := dst.Write(block)
			if e == nil && n != len(block) {
				e = io.ErrShortWrite
			}
			if e != nil {
				writeErr = e
				return
			}
			free <- block[:cap(block)]
		}
	}()
	created := 0
	var total int64
	var readErr error
	for readErr == nil {
		var block []byte
		select {
		case <-writerDone:
			readErr = writeErr
		case block = <-free:
		default:
			if created < chunks {
				block = make([]byte, chunkSize)
				created++
			} else {
				select {
				case block = <-free:
				case <-writerDone:
					readErr = writeErr
				}
			}
		}
		if readErr != nil {
			break
		}
		if readErr = deadline(); readErr != nil {
			break
		}
		var n int
		n, readErr = io.ReadFull(src, block)
		total += int64(n)
		if total > limit {
			readErr = errors.New("recording exceeds byte limit")
			break
		}
		if n > 0 {
			select {
			case pending <- block[:n]:
			case <-writerDone:
				readErr = writeErr
			}
		}
	}
	close(pending)
	<-writerDone
	if writeErr != nil {
		return writeErr
	}
	if total > 0 && (readErr == io.EOF || readErr == io.ErrUnexpectedEOF) {
		return nil
	}
	return readErr
}
