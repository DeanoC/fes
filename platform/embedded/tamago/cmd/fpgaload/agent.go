//go:build tamago && arm64 && de25nano && de25tenfootserial

// SPDX-License-Identifier: GPL-3.0-or-later
package main

import (
	"context"
	"errors"
	"fmt"
	"io/fs"
	"time"

	"github.com/DeanoC/fes/platform/embedded/tamago/adv7513"
	"github.com/DeanoC/fes/platform/embedded/tamago/agentapi"
	"github.com/DeanoC/fes/platform/embedded/tamago/block"
	"github.com/DeanoC/fes/platform/embedded/tamago/board"
	"github.com/DeanoC/fes/platform/embedded/tamago/board/de25nano"
	"github.com/DeanoC/fes/platform/embedded/tamago/gic"
	"github.com/DeanoC/fes/platform/embedded/tamago/network"
	"github.com/DeanoC/fes/platform/embedded/tamago/ota"
	"github.com/DeanoC/fes/platform/embedded/tamago/wdt"
)

func startProgramAgent(
	ctx context.Context,
	iface *network.Interface,
	g *gic.Controller,
	wdtSup *wdt.Supervisor,
	hdmiCtrl *adv7513.HDMIController,
	storageMetrics *block.Metrics,
	vol fs.FS,
	writableFS agentapi.PackageFS,
) (func(), error) {
	spec, enabled, err := parseProgramAgentSpec()
	if err != nil {
		return func() {}, err
	}
	if !enabled {
		return func() {}, nil
	}
	if !de25nano.NetworkEnabled() || iface == nil {
		return func() {}, errors.New("native agentapi requires an active network interface")
	}

	var token string
	if !spec.AllowUnauthenticated {
		token, err = agentapi.ReadBearerToken(vol, agentapi.DefaultTokenPath)
		if err != nil {
			return func() {}, fmt.Errorf("load native agentapi token: %w", err)
		}
	}

	var otaMgr *ota.Manager
	if spec.OTA {
		if writableFS == nil {
			return func() {}, errors.New("native agentapi OTA requires writable storage")
		}
		otaCfg := ota.Config{Board: board.Name}
		if _, ok := de25nano.WallTime(); ok {
			otaCfg.Now = func() time.Time {
				t, _ := de25nano.WallTime()
				return t
			}
		}
		otaCtx, otaCancel := context.WithTimeout(ctx, 5*time.Second)
		otaMgr, err = ota.Open(otaCtx, writableFS, otaCfg)
		otaCancel()
		if err != nil {
			return func() {}, fmt.Errorf("open native OTA manager: %w", err)
		}
		st := otaMgr.Status()
		fmt.Printf("FES_NATIVE_OTA_READY active_slot=%s phase=%s generation=%d\n", st.ActiveSlot, st.Phase, st.Generation)
	}

	var pkgStore *agentapi.FATPackageStore
	if spec.Packages {
		if writableFS == nil {
			return func() {}, errors.New("native agentapi package store requires writable storage")
		}
		pkgCtx, pkgCancel := context.WithTimeout(ctx, 5*time.Second)
		pkgStore, err = agentapi.OpenFATPackageStore(pkgCtx, writableFS, agentapi.FATPackageStoreConfig{})
		pkgCancel()
		if err != nil {
			return func() {}, fmt.Errorf("open native core package store: %w", err)
		}
		pkgStats := pkgStore.Stats()
		fmt.Printf("FES_NATIVE_PACKAGES_READY packages=%d selections=%d\n", pkgStats.Packages, pkgStats.Selections)
	}

	ctrl := agentapi.NewStateController(agentapi.StateControllerConfig{
		Board:   board.Name,
		Address: iface.Address(),
	})
	svc, err := agentapi.NewService(agentapi.ServiceConfig{
		Endpoint:             iface,
		Port:                 spec.Port,
		TargetID:             spec.TargetID,
		Token:                token,
		AllowUnauthenticated: spec.AllowUnauthenticated,
		AdvertiseMDNS:        spec.MDNS,
		MDNSInstance:         spec.MDNSInstance,
		MDNSHost:             spec.MDNSHost,
		Controller:           ctrl,
		Packages:             pkgStore,
		OTA:                  otaMgr,
		HDMI:                 hdmiCtrl,
		Storage:              storageMetrics,
		Watchdog:             wdtSup,
		Clock:                de25nano.WallClock(),
		GIC:                  g,
		OnError: func(err error) {
			fmt.Printf("FES_NATIVE_AGENT_ERROR err=%q\n", err)
		},
	})
	if err != nil {
		return func() {}, err
	}
	if err := svc.Start(ctx); err != nil {
		return func() {}, err
	}
	fmt.Printf("FES_NATIVE_AGENT_READY addr=%s target_id=%s mdns=%t ota=%t packages=%t\n", svc.Addr(), spec.TargetID, spec.MDNS, spec.OTA, spec.Packages)
	return func() {
		stopCtx, cancel := context.WithTimeout(context.Background(), 2*time.Second)
		defer cancel()
		_ = svc.Stop(stopCtx)
	}, nil
}
