// SPDX-License-Identifier: GPL-3.0-or-later

package main

import (
	"bytes"
	"encoding/json"
	"os"
	"path/filepath"
	"testing"

	"github.com/blacktop/go-plist"
)

func readDict(t *testing.T, path string) map[string]any {
	t.Helper()
	raw, err := os.ReadFile(path)
	if err != nil {
		t.Fatal(err)
	}
	doc := map[string]any{}
	if _, err := plist.Unmarshal(raw, &doc); err != nil {
		t.Fatal(err)
	}
	return doc
}

func TestApplyLocale(t *testing.T) {
	root := t.TempDir()
	prefs := filepath.Join(root, "private/var/mobile/Library/Preferences")
	global := filepath.Join(prefs, ".GlobalPreferences.plist")
	if err := os.MkdirAll(prefs, 0o755); err != nil {
		t.Fatal(err)
	}
	if err := writePlist(global, map[string]any{"Other": "kept"}); err != nil {
		t.Fatal(err)
	}
	want := localeSettings{Locale: "en_US", Languages: []string{"en-US", "de-DE"}, Hour24: "yes", Dark: "yes",
		TextSize: "UICTContentSizeCategoryXL", ReduceMotion: "yes", BoldText: "no",
		// Distinct Android locales (e.g. de-DE and de-DE-u-nu-latn) can request the same keyboard.
		Keyboards: []string{"en_US", "de_DE", "de_DE"}}
	if err := applyLocale(root, want); err != nil {
		t.Fatal(err)
	}
	doc := readDict(t, global)
	langs, _ := doc["AppleLanguages"].([]any)
	if doc["Other"] != "kept" || doc["AppleLocale"] != "en_US" || len(langs) != 2 || langs[1] != "de-DE" ||
		doc["AppleICUForce24HourTime"] != true || doc["AppleICUForce12HourTime"] != false {
		t.Fatalf("global preferences %#v", doc)
	}
	style := readDict(t, filepath.Join(prefs, "com.apple.uikitservices.userInterfaceStyleMode.plist"))
	if v, ok := style["UserInterfaceStyleMode"].(uint64); !ok || v != 2 {
		t.Fatalf("style %#v", style)
	}
	if kbs, _ := readDict(t, global)["AppleKeyboards"].([]any); len(kbs) != 3 || kbs[0] != "en_US" || kbs[1] != "emoji@sw=Emoji" || kbs[2] != "de_DE" {
		t.Fatalf("keyboards %#v", kbs)
	}
	if ui := readDict(t, filepath.Join(prefs, "com.apple.UIKit.plist")); ui["UIPreferredContentSizeCategoryName"] != "UICTContentSizeCategoryXL" {
		t.Fatalf("text size %#v", ui)
	}
	if ax := readDict(t, filepath.Join(prefs, "com.apple.Accessibility.plist")); ax["ReduceMotionEnabled"] != true ||
		ax["EnhancedTextLegibilityEnabled"] != false {
		t.Fatalf("accessibility %#v", ax)
	}

	// A change made in iOS stays while Android's settings are the same.
	if err := writePlist(global, map[string]any{"AppleLocale": "fr_FR"}); err != nil {
		t.Fatal(err)
	}
	if err := applyLocale(root, want); err != nil {
		t.Fatal(err)
	}
	if doc := readDict(t, global); doc["AppleLocale"] != "fr_FR" {
		t.Fatalf("iOS's choice overwritten: %#v", doc)
	}
	// Android's change is written.
	want.Locale = "de_DE"
	if err := applyLocale(root, want); err != nil {
		t.Fatal(err)
	}
	if doc := readDict(t, global); doc["AppleLocale"] != "de_DE" {
		t.Fatalf("Android's change not written: %#v", doc)
	}
}

func TestApplyLocaleRejects(t *testing.T) {
	for _, s := range []localeSettings{{Locale: "en US"},
		{Languages: []string{"en-US", "x;y"}}, {Hour24: "maybe"}, {TextSize: "huge"}, {BoldText: "1"}, {Keyboards: []string{"de-DE"}}} {
		if err := applyLocale(t.TempDir(), s); err == nil {
			t.Errorf("%#v accepted", s)
		}
	}
}

// A run that names only some settings keeps the others' stamp: a choice made in iOS
// afterwards stays when the next run names them again with Android's unchanged values.
func TestApplyLocalePartialKeepsStamp(t *testing.T) {
	root := t.TempDir()
	prefs := filepath.Join(root, "private/var/mobile/Library/Preferences")
	style := filepath.Join(prefs, "com.apple.uikitservices.userInterfaceStyleMode.plist")
	if err := applyLocale(root, localeSettings{Dark: "yes"}); err != nil {
		t.Fatal(err)
	}
	if err := writePlist(style, map[string]any{"UserInterfaceStyleMode": 1}); err != nil { // light, chosen in iOS
		t.Fatal(err)
	}
	if err := applyLocale(root, localeSettings{Locale: "de_DE"}); err != nil {
		t.Fatal(err)
	}
	if err := applyLocale(root, localeSettings{Locale: "de_DE", Dark: "yes"}); err != nil {
		t.Fatal(err)
	}
	if v, ok := readDict(t, style)["UserInterfaceStyleMode"].(uint64); !ok || v != 1 {
		t.Fatalf("iOS's appearance overwritten: %#v", v)
	}
}

// A preference file that cannot be read as a dictionary is left as it is.
func TestApplyLocaleUndecodableKept(t *testing.T) {
	root := t.TempDir()
	prefs := filepath.Join(root, "private/var/mobile/Library/Preferences")
	if err := os.MkdirAll(prefs, 0o755); err != nil {
		t.Fatal(err)
	}
	global := filepath.Join(prefs, ".GlobalPreferences.plist")
	bad := []byte("bplist00 not really")
	if err := os.WriteFile(global, bad, 0o644); err != nil {
		t.Fatal(err)
	}
	if err := applyLocale(root, localeSettings{Locale: "en_US"}); err == nil {
		t.Error("an undecodable file was taken")
	}
	if raw, _ := os.ReadFile(global); string(raw) != string(bad) {
		t.Errorf("file changed: %q", raw)
	}
}

func TestIslandPreference(t *testing.T) {
	root := t.TempDir()
	path := filepath.Join(root, "private/var/Managed Preferences/mobile/com.apple.springboard.plist")
	if err := mergePlist(path, map[string]any{"SBDontLockEver": true, "SBDisallowGlassTime": true}); err != nil {
		t.Fatal(err)
	}
	for _, on := range []bool{true, true, false} {
		if err := islandPreference(root, on); err != nil {
			t.Fatal(err)
		}
		d := readDict(t, path)
		if d["SBAlwaysRenderSystemApertureFillOnGPU"] != on || d["SBDontLockEver"] != true || d["SBDisallowGlassTime"] != true {
			t.Fatal(d)
		}
	}
	if err := os.WriteFile(path, []byte("unknown"), 0o644); err != nil {
		t.Fatal(err)
	}
	if islandPreference(root, true) == nil {
		t.Fatal("invalid policy accepted")
	}
	if b, err := os.ReadFile(path); err != nil || string(b) != "unknown" {
		t.Fatal("invalid policy overwritten")
	}
}

func TestSpringBoardPolicyWriters(t *testing.T) {
	root := t.TempDir()
	path := filepath.Join(root, springBoardManagedRelPath)
	if err := mergePlist(path, map[string]any{"Other": true, "SBDisallowGlassTime": true}); err != nil {
		t.Fatal(err)
	}
	if err := islandPreference(root, true); err != nil {
		t.Fatal(err)
	}
	for _, lock := range []bool{false, true} {
		if err := syncSpringBoardManagedPrefs(root, &lock, nil); err != nil {
			t.Fatal(err)
		}
		doc := readDict(t, path)
		_, set := doc["SBDontLockEver"]
		if set == lock || doc["Other"] != true || doc[islandFillKey] != true || doc["SBDisallowGlassTime"] != nil {
			t.Fatal(doc)
		}
	}
	link := path + ".original"
	if err := os.Rename(path, link); err != nil {
		t.Fatal(err)
	}
	if err := os.Symlink(link, path); err != nil {
		t.Fatal(err)
	}
	if islandPreference(root, false) == nil {
		t.Fatal("followed symlink")
	}
}

func TestUKLocale(t *testing.T) {
	for _, locale := range []string{"en_GB", "cy-GB", "gd_Latn_GB", "en_gb@calendar=gregorian"} {
		if !ukLocale(locale) {
			t.Errorf("missed %s", locale)
		}
	}
	for _, locale := range []string{"en", "GB", "en_US", "en_IE", "en_GBR", "en_US@rg=GB", "en-US-u-rg-gbzzzz"} {
		if ukLocale(locale) {
			t.Errorf("unexpected match for %s", locale)
		}
	}
}

func TestPhoneSalesRegion(t *testing.T) {
	root := t.TempDir()
	path := filepath.Join(root, registryDir, registryFile)
	cache := filepath.Join(root, "private/var/containers/Shared/SystemGroup/systemgroup.com.apple.mobilegestaltcache/Library/Caches/com.apple.MobileGestalt.plist")
	write := func(path string, data []byte) {
		t.Helper()
		if err := os.MkdirAll(filepath.Dir(path), 0755); err != nil {
			t.Fatal(err)
		}
		if err := os.WriteFile(path, data, 0644); err != nil {
			t.Fatal(err)
		}
	}
	registry := func(model, region, number string) []byte {
		tree := identityTree(map[string]string{"model": model})
		for _, key := range []string{"model-number", "region-info", "regulatory-model-number", "serial-number"} {
			tree.props = append(tree.props, dtProp{name: key, placeholder: true})
		}
		reg := buildRegistry(tree, false)
		props := &reg.children[1].props
		props.set("region-info", vData(region+"\x00"))
		props.set("regulatory-model-number", vData(number+"\x00"))
		return serializeRegistry(nodeValue(reg))
	}
	check := func(want []byte, invalidated bool) {
		t.Helper()
		got, err := os.ReadFile(path)
		if err != nil || !bytes.Equal(got, want) {
			t.Fatalf("unexpected registry (%v)", err)
		}
		if _, err := os.Stat(cache); invalidated && !os.IsNotExist(err) || !invalidated && err != nil {
			t.Fatalf("cache invalidation wanted %v, stat returned %v", invalidated, err)
		}
	}
	apply := func(locale string) {
		t.Helper()
		if err := applyLocale(root, localeSettings{Locale: locale}); err != nil {
			t.Fatal(err)
		}
	}
	stock := registry(phoneModel, "CH/A", "A2649")
	uk := registry(phoneModel, "B/A", "A2882")
	apply("en_GB") // already set on an older install, without a registry yet
	write(path, stock)
	write(cache, []byte("old"))
	apply("en_GB")
	check(uk, true)
	write(cache, []byte("rebuilt"))
	apply("en_GB")
	apply("")
	check(uk, false)
	write(path, stock) // fwprep rebuilt from the retained tree
	apply("en_GB")
	check(uk, true)
	write(cache, []byte("UK"))
	apply("en_US")
	check(stock, true)
	// Rebuilding the registry and leaving GB in one boot must also clear the cache.
	apply("en_GB")
	write(cache, []byte("UK"))
	write(path, stock)
	apply("en_US")
	check(stock, true)

	// Interrupt the switch after ownership is recorded, before registry
	// replacement. A nonempty directory makes cache invalidation fail.
	blocker := filepath.Join(cache, "keep")
	write(blocker, []byte("block"))
	if err := applyLocale(root, localeSettings{Locale: "en_GB"}); err == nil {
		t.Fatal("expected cache invalidation failure")
	}
	check(stock, false)
	stamp := filepath.Join(root, localeStamp)
	raw, err := os.ReadFile(stamp)
	var pending localeSettings
	if err != nil || json.Unmarshal(raw, &pending) != nil || !pending.UKPhone || pending.Locale != "en_GB" {
		t.Fatalf("ownership was not recorded before the switch: %s (%v)", raw, err)
	}
	if err := os.Remove(blocker); err != nil {
		t.Fatal(err)
	}
	if err := os.Remove(cache); err != nil {
		t.Fatal(err)
	}
	// The preferences were already applied. Switching straight back to
	// the previous locale must restore them, even without a GB retry.
	apply("en_US")
	check(stock, true)
	global := filepath.Join(root, "private/var/mobile/Library/Preferences/.GlobalPreferences.plist")
	if got := readDict(t, global)["AppleLocale"]; got != "en_US" {
		t.Fatalf("locale after interrupted UK switch = %v", got)
	}
	write(stamp, raw)
	if err := mergePlist(global, map[string]any{"AppleLocale": "en_GB"}); err != nil {
		t.Fatal(err)
	}
	// Also model interruption after the registry was replaced but before
	// committing the new locale stamp. Retry must retain ownership.
	write(path, uk)
	apply("en_GB")
	check(uk, true)
	apply("en_US")
	check(stock, true)
	for _, other := range [][]byte{
		uk, // A UK registry that fwprep did not set.
		registry("iPad14,1", "CH/A", "A2649"),
		registry(phoneModel, "LL/A", "A2649"),
		registry(phoneModel, "CH/A", "A2884"),
	} {
		write(path, other)
		write(cache, []byte("keep"))
		apply("cy_GB")
		apply("zh_CN")
		check(other, false)
	}
}
