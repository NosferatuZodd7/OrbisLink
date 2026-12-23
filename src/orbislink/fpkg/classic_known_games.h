// SPDX-License-Identifier: AGPL-3.0-or-later
//
// Written by scripts/make-classic-games.py; do not edit. The settings and
// scripts are those of PS2-Configs (github.com/Exodius/PS2-Configs), released
// into the public domain with the Unlicense; the notes are its authors'.
#pragma once

namespace orbislink::fpkg {

struct KnownGame
{
	const char *serials; // "SLUS-20013 SLES-50432"
	bool jakOnly;        // tested with, or written for, the newer emulator ("Jak v2")
	const char *text;    // options, one a line; or a script
};

inline constexpr KnownGame kKnownSettings[] = {
	{"SCAJ-20016", false,
		"--fpu-accurate-range=0x1485C4,0x148724\n"},
	// Same fix for terrain textures
	{"SCAJ-20104 SCES-52424 SCKA-20082 SLPS-25418 SLPS-73218 SLUS-20851", false,
		"--gs-kernel-cl=\"mipmap\"\n"
		"--gs-kernel-cl-up=\"mipmap2x2\"\n"
		"--gs-use-mipmap=1\n"},
	{"SCAJ-20129 SCKA-20058 SLES-54138 SLES-54335 SLPS-25457 SLPS-25683 SLUS-21344", true,
		"--fpu-no-clamping=0\n"
		"--fpu-clamp-results=1\n"
		"--vu0-no-clamping=0\n"
		"--vu0-clamp-results=1\n"
		"--vu1-no-clamping=0\n"
		"--vu1-clamp-results=1\n"
		"--cop2-no-clamping=0\n"
		"--cop2-clamp-results=1\n"
		"--vu0-opt-flags=1\n"
		"--vu1-opt-flags=1\n"
		"--cop2-opt-flags=1\n"
		"--vu0-const-prop=0\n"
		"--vu1-const-prop=0\n"
		"--vu1-jr-cache-policy=newprog\n"
		"--vu1-jalr-cache-policy=newprog\n"
		"--vu0-jr-cache-policy=newprog\n"
		"--vu0-jalr-cache-policy=newprog\n"},
	// Once again, same fix for terrain textures.
	{"SCAJ-20173 SCES-54041 SCKA-20070 SLPS-25629 SLPS-73250 SLUS-21346", false,
		"--gs-kernel-cl=\"mipmap\"\n"
		"--gs-kernel-cl-up=\"mipmap2x2\"\n"
		"--gs-use-mipmap=1\n"},
	// Fix for flickering models and textures
	{"SCES-50246 SLUS-20346", false,
		"--vu0-no-clamping=0\n"
		"--vu0-clamp-operands=1\n"
		"--vu0-clamp-results=1\n"
		"--vu1-no-clamping=0\n"
		"--vu1-clamp-operands=1\n"
		"--vu1-clamp-results=1\n"
		"--cop2-no-clamping=0\n"
		"--cop2-clamp-operands=1\n"
		"--cop2-clamp-results=1\n"},
	// Fix for misplaced objects, still require fix for texturing problems.
	{"SCES-50354", false,
		"--fpu-no-clamping=1\n"},
	// Fix for terain textures
	{"SCES-50410 SLPS-25052 SLUS-20152", false,
		"--gs-kernel-cl=\"mipmap\"\n"
		"--gs-kernel-cl-up=\"mipmap2x2\"\n"
		"--gs-use-mipmap=1\n"},
	// Fix for flickering textures
	{"SCES-50885 SCES-51102 SCES-51103 SCES-51104 SCES-51105 SCPS-15025 SCPS-19152 SCPS-19308 SLUS-20685", false,
		"--gs-use-mipmap=1\n"
		"--gs-kernel-cl=\"mipmap\"\n"
		"--gs-kernel-cl-up=\"mipmap2x2\"\n"},
	// fix lag during cutscenes
	{"SCES-51159 SCES-51426 SLUS-21437", false,
		"--vu1-mpg-cycles=950\n"},
	// "fpu-accurate-range"Fixes the crash on Chapter 5 in the ambush.
	{"SCES-52758", true,
		"--ee-block-validation=PageProt\n"
		"--vu1-opt-flags=1\n"
		"--vu1-jr-cache-policy=newprog\n"
		"--vu1-jalr-cache-policy=newprog\n"
		"--vu1-mpg-cycles=2050\n"
		"--gs-frontend-opt-mode=2\n"
		"--gs-adaptive-frameskip=1\n"
		"--fpu-accurate-range=0x28C154,0x28C5B0\n"},
	// Fixes missing characters.
	{"SCKA-20016 SLES-51799 SLPS-25230 SLUS-20643", false,
		"--vif1-instant-xfer=0\n"
		"--gs-progressive=1\n"},
	// Looks like it fix all graphical issues excluding purple effect in Forest at start of game
	{"SCKA-20079 SLES-54644 SLPM-66419 SLPM-66782 SLUS-21452", false,
		"--gs-progressive=1\n"
		"--gs-upscale=Point\n"
		"--vu-hack-triace=1\n"
		"--gs-kernel-cl-up=\"up2x2simple\"\n"},
	// fix for graphical glitches, specially the missing ground.
	{"SCKA-20090 SLES-54490 SLPM-66550 SLPM-74241 SLUS-21503", false,
		"--vu0-no-clamping=0\n"
		"--vu1-no-clamping=0\n"
		"--vu0-clamp-operands=1\n"
		"--vu0-clamp-results=1\n"
		"--vu1-clamp-operands=1\n"
		"--vu1-clamp-results=1\n"
		"--cop2-no-clamping=0\n"
		"--cop2-clamp-operands=1\n"
		"--cop2-clamp-results=1\n"},
	// fix for graphical corruption and upside down characters/assets
	{"SCKA-20101 SLPM-47642 SLUS-21574", false,
		"--vu0-no-clamping=1\n"
		"--vu0-clamp-results=1\n"
		"--vu1-no-clamping=0\n"
		"--vu1-clamp-results=1\n"
		"--cop2=trans\n"},
	// Fix control after exiting the menu, and graphic bugs. 0x1C0000,0x1D0000 range can be clamped is someone will find it slow.
	{"SCKA-20119 SLPS-25841 SLPS-25842", false,
		"--fpu-accurate-range=0x1C0000,0x1D0000\n"
		"--gs-use-clut-merge=1\n"
		"--gs-kernel-cl=\"clutmerge\"\n"
		"--gs-kernel-cl-up=\"clutmerge2x2\"\n"},
	{"SCUS-97399", true,
		"--vu0-opt-flags=1\n"
		"--vu1-opt-flags=1\n"
		"--cop2-opt-flags=1\n"
		"--vu0-const-prop=0\n"
		"--vu1-const-prop=0\n"
		"--vu1-jr-cache-policy=newprog\n"
		"--vu1-jalr-cache-policy=newprog\n"
		"--vu0-jr-cache-policy=newprog\n"
		"--vu0-jalr-cache-policy=newprog\n"
		"--vu1-mpg-cycles=800\n"},
	{"SCUS-97481", true,
		"--vu0-opt-flags=1\n"
		"--vu1-opt-flags=1\n"
		"--cop2-opt-flags=1\n"
		"--vu0-const-prop=0\n"
		"--vu1-const-prop=0\n"
		"--vu1-jr-cache-policy=newprog\n"
		"--vu1-jalr-cache-policy=newprog\n"
		"--vu0-jr-cache-policy=newprog\n"
		"--vu0-jalr-cache-policy=newprog\n"
		"--vu1-mpg-cycles=1000\n"},
	{"SLES-50432 SLPM-65190 SLUS-20013", false,
		"--vu0-no-clamping=0\n"
		"--vu1-no-clamping=0\n"
		"--vu0-clamp-results=1\n"
		"--vu1-clamp-results=1\n"
		"--fpu-no-clamping=0\n"
		"--cop2-no-clamping=0\n"
		"--fpu-clamp-results=1\n"
		"--cop2-clamp-results=1\n"},
	{"SLES-50672 SLPS-25139 SLPS-25140 SLPS-25291 SLUS-20035", false,
		"--vif1-instant-xfer=0\n"
		"--vu1-no-clamping=0\n"},
	// Fix vertical lines/stripes, car reflections still bugged. Different gs plugin, and clamping vu0/1 cop2 don't help.
	{"SLES-50731 SLUS-20362", false,
		"--gs-uprender=none\n"},
	{"SLES-51189 SLES-53481 SLKA-25261 SLPM-65826 SLPM-66599 SLUS-20604", false,
		"--vu1=jit-sync\n"},
	// Fix for freeze after leaving the first area.
	{"SLES-51445", false,
		"--fpu-accurate-range=0x14D040,0x14D070\n"},
	// Fix for missing character models/textures
	// This is wrong value, but work due to UB.
	// I can't personally fix it, and it work, so..
	{"SLES-51479 SLPM-55001 SLPM-65802 SLPS-25275 SLUS-20639", false,
		"--vu-xgkick-delay=0.58\n"},
	// Fix for graphical corruptions, require "JAK" emu.
	{"SLES-51481 SLKA-25027 SLPM-65649 SLPS-25239 SLUS-20651", true,
		"--vu1-no-clamping=0\n"
		"--vu1-clamp-operands=1\n"
		"--vu1-clamp-results=1\n"
		"--gs-adaptive-frameskip=1\n"},
	// fixes black screen after ps2 logo
	// eliminates micro-freezes during races
	{"SLES-51511 SLPM-65580 SLPM-66067 SLUS-20649", true,
		"--vu1=jit-sync\n"
		"--vu0-di-bits=0\n"
		"--vu1-di-bits=0\n"
		"--ee-cycle-scalar=2.0\n"
		"--ee-sif0-cycle-scalar=2.11\n"
		"--iop-cycle-scalar=2.0\n"
		"--host-audio-latency=2.57\n"
		"--vu1-mpg-cycles=424\n"
		"--vu0-mpg-cycles=424\n"
		"--vu1-jr-cache-policy=newprog\n"
		"--vu1-jalr-cache-policy=newprog\n"
		"--vu0-jr-cache-policy=newprog\n"
		"--vu0-jalr-cache-policy=newprog\n"},
	// Fix for missing enemies in the gyms
	{"SLES-51753 SLES-51754 SLUS-20550", false,
		"--gs-use-mipmap=1\n"
		"--gs-kernel-cl=\"mipmap\"\n"
		"--gs-kernel-cl-up=\"mipmap2x2\"\n"},
	// fix for graphical glitches.
	{"SLES-51823 SLUS-20511", true,
		"--fpu-no-clamping=0\n"
		"--fpu-clamp-results=1\n"
		"--vu0-no-clamping=0\n"
		"--vu0-clamp-results=1\n"
		"--vu1-no-clamping=0\n"
		"--vu1-clamp-results=1\n"
		"--cop2-no-clamping=0\n"
		"--cop2-clamp-results=1\n"
		"--vu0-opt-flags=1\n"
		"--vu1-opt-flags=1\n"
		"--cop2-opt-flags=1\n"
		"--vu0-const-prop=0\n"
		"--vu1-jr-cache-policy=newprog\n"
		"--vu1-jalr-cache-policy=newprog\n"
		"--vu0-jalr-cache-policy=newprog\n"},
	// SPS Fix
	{"SLES-51877 SLKA-25130 SLPM-65499 SLUS-20795", false,
		"--vu0-no-clamping=0\n"
		"--vu0-clamp-results=1\n"
		"--vu1-no-clamping=0\n"
		"--vu1-clamp-results=1\n"
		"--cop2-no-clamping=0\n"
		"--cop2-clamp-results=1\n"},
	// Fixed green, blue and red graphical issues. The game works better.
	{"SLES-51954 SLUS-20814", false,
		"--vu0-no-clamping=0\n"
		"--vu1-no-clamping=0\n"
		"--vu0-clamp-operands=1\n"
		"--vu0-clamp-results=1\n"
		"--vu1-clamp-operands=1\n"
		"--vu1-clamp-results=1\n"
		"--cop2-no-clamping=0\n"
		"--cop2-clamp-operands=1\n"
		"--cop2-clamp-results=1\n"},
	// Fix for texture glitches
	{"SLES-51958 SLUS-20684", false,
		"--gs-kernel-cl=\"mipmap\"\n"
		"--gs-kernel-cl-up=\"mipmap2x2\"\n"
		"--gs-use-mipmap=1\n"},
	// Fix for graphical issues
	{"SLES-51968 SLUS-20680", false,
		"--vu0-no-clamping=0\n"
		"--vu1-no-clamping=0\n"
		"--vu0-clamp-operands=1\n"
		"--vu0-clamp-results=1\n"
		"--vu1-clamp-operands=1\n"
		"--vu1-clamp-results=1\n"
		"--cop2-no-clamping=0\n"
		"--cop2-clamp-operands=1\n"
		"--cop2-clamp-results=1\n"},
	// fix for blackscreen after PS2 Logo.
	{"SLES-52095 SLKA-15032 SLPM-62462 SLPM-62621 SLUS-20712", false,
		"--vu1=jit-sync\n"},
	{"SLES-52278 SLES-52279 SLES-52280 SLES-52281 SLES-52282 SLUS-20671", false,
		"--vif1-instant-xfer=0\n"},
	// fix for missing character models tested wit Jak Emu
	{"SLES-52341 SLUS-20179", true,
		"--vu0-no-clamping=0\n"
		"--vu0-clamp-results=1\n"
		"--vu1-no-clamping=0\n"
		"--vu1-clamp-results=1\n"
		"--cop2-no-clamping=0\n"
		"--cop2-clamp-results=1\n"},
	{"SLES-52570 SLPM-66468 SLUS-20595", true,
		"--ee-cycle-scalar=3.11\n"
		"--iop-cycle-scalar=0.58\n"
		"--vu1-mpg-cycles=1650\n"
		"--vu0-mpg-cycles=1650\n"
		"--host-audio-latency=2.7\n"
		"--host-vsync=1\n"
		"--vu0-opt-flags=1\n"
		"--vu1-opt-flags=1\n"
		"--cop2-opt-flags=1\n"
		"--vu0-const-prop=0\n"
		"--vu1-const-prop=0\n"
		"--vu1-jr-cache-policy=newprog\n"
		"--vu1-jalr-cache-policy=newprog\n"
		"--vu0-jr-cache-policy=newprog\n"
		"--vu0-jalr-cache-policy=newprog\n"},
	// Fix for black screen after ps2 logo and graphical glitches.
	{"SLES-52670 SLUS-21033", false,
		"--vu1=jit-sync\n"
		"--vif1-instant-xfer=0\n"},
	// fix graphic and physics, there are still issue with fmv, and minor stering issue.
	{"SLES-52963 SLUS-20845", false,
		"--vu0-no-clamping=0\n"
		"--vu1-no-clamping=0\n"
		"--vu0-clamp-operands=1\n"
		"--vu0-clamp-results=1\n"
		"--vu1-clamp-operands=1\n"
		"--vu1-clamp-results=1\n"},
	// Fixes missing hud/UI elements.
	{"SLES-53065 SLPS-25316 SLPS-25484", false,
		"--gs-use-clut-merge=1\n"
		"--gs-kernel-cl=\"clutmerge\"\n"
		"--gs-kernel-cl-up=\"clutmerge2x2\"\n"},
	// fix for flickering polygons.
	{"SLES-53366 SLPM-65947 SLPM-66744 SLUS-21154", false,
		"--vu0-no-clamping=0\n"
		"--vu0-clamp-operands=1\n"
		"--vu0-clamp-results=1\n"
		"--vu1-no-clamping=0\n"
		"--vu1-clamp-operands=1\n"
		"--vu1-clamp-results=1\n"},
	// Fix for graphical glitches, menu speed and audio.
	{"SLES-53524 SLES-53525 SLUS-21087", true,
		"--gs-override-small-tri-area=1\n"
		"--vif1-instant-xfer=0\n"
		"--ee-cycle-scalar=1.8\n"
		"--ee-sif1-cycle-scalar=1.8\n"
		"--iop-cycle-scalar=0.8\n"
		"--iop-sif1-cycle-scalar=1.5\n"
		"--vu-t-bit=1\n"},
	// Fixes shadows
	{"SLES-53974 SLPM-65888 SLPM-66481 SLUS-21207", false,
		"--gs-kernel-cl-up=\"up2x2skipinterp\"\n"
		"--gs-optimize-30fps=1\n"},
	// Fix for performance issues. PS4 Pro required for full speed.
	{"SLES-54085 SLPM-65998 SLPM-66409 SLPM-66637 SLPM-66854 SLUS-21317", true,
		"--gs-motion-factor=50\n"
		"--host-audio-latency=0.01\n"
		"--gs-kernel-cl=\"h2lpool\"\n"
		"--gs-kernel-cl-up=\"h2lpool2x2\"\n"
		"--gs-h2l-list-opt=1\n"
		"--gs-h2l-accurate-hash=1\n"},
	// Fix for missing life bars and other UI elements.
	{"SLES-54164 SLES-54945 SLKA-25407 SLPS-25690 SLPS-25815 SLUS-21441 SLUS-21678", false,
		"--gs-use-clut-merge=1\n"
		"--gs-kernel-cl=\"clutmerge\"\n"
		"--gs-kernel-cl-up=\"clutmerge2x2\"\n"},
	// Fix for flickering textures and geometry
	{"SLES-54308 SLPM-66031 SLPM-74244 SLUS-21194", false,
		"--gs-use-clut-merge=1\n"
		"--gs-kernel-cl=\"clutmerge\"\n"
		"--gs-kernel-cl-up=\"clutmerge2x2\"\n"},
	// Fix for lines in terrain textures and flickering textures
	{"SLES-54454 SLPS-25607 SLPS-25608 SLPS-73254 SLUS-21397", false,
		"--gs-kernel-cl=\"mipmap\"\n"
		"--gs-kernel-cl-up=\"mipmap2x2\"\n"
		"--gs-use-mipmap=1\n"},
	{"SLES-55280 SLPS-25525 SLPS-25783 SLPS-25915", true,
		"--force-frame-blend=1\n"
		"--gs-use-deferred-l2h=0\n"},
	{"SLES-55367 SLKA-25449 SLUS-21746", true,
		"--ee-kernel-hle=1\n"
		"--ee-injection-kernel=1\n"
		"--ee-injection-title=1\n"
		"--ee-cycle-scalar=1.9\n"
		"--safe-area-min=1.0\n"
		"--vu0-no-clamping=0\n"
		"--vu0-clamp-operands=1\n"
		"--vu0-clamp-results=1\n"
		"--vu1-no-clamping=0\n"
		"--vu1-clamp-operands=1\n"
		"--vu1-clamp-results=1\n"
		"--cop2-no-clamping=0\n"
		"--cop2-clamp-operands=1\n"
		"--cop2-clamp-results=1\n"},
	// fix for graphical glitches, Jak Emu used
	{"SLPS-25479 SLUS-21254", true,
		"--gs-kernel-cl=\"mipmap\"\n"
		"--gs-kernel-cl-up=\"mipmap2x2\"\n"
		"--gs-use-mipmap=1\n"
		"--vu0-no-clamping=0\n"
		"--vu1-no-clamping=0\n"
		"--vu0-clamp-results=1\n"
		"--vu1-clamp-results=1\n"
		"--fpu-no-clamping=0\n"
		"--cop2-no-clamping=0\n"
		"--fpu-clamp-results=1\n"
		"--cop2-clamp-results=1\n"},
	// same as Anthology, which VI is a patched-out section of; substantial slowdown during combat has been mitigated.
	{"SLPS-25559 SLPS-25736", true,
		"--gs-upscale=point\n"
		"--gs-motion-factor=25\n"
		"--host-audio-latency=0.01\n"
		"--gs-ignore-dirty-page-border=1\n"
		"--gs-kernel-cl=\"h2lpool\"\n"
		"--gs-kernel-cl-up=\"h2lpool2x2\"\n"
		"--gs-h2l-list-opt=1\n"
		"--gs-h2l-accurate-hash=1\n"},
	// Fixes black screen after ps2 logo and graphical glitches
	{"SLPS-25854 SLUS-21779", false,
		"--vu1=jit-sync\n"
		"--vif1-instant-xfer=0\n"},
	{"SLPS-25983", true,
		"--force-frame-blend=1\n"
		"--gs-use-deferred-l2h=0\n"
		"--gs-use-clut-merge=1\n"
		"--gs-kernel-cl=\"clutmerge\"\n"
		"--gs-kernel-cl-up=\"clutmerge2x2\"\n"},
	// Fix freeze, and graphical issues
	{"SLPS-28542", false,
		"--fpu-accurate-range=0x1C0000,0x1D0000\n"
		"--gs-use-clut-merge=1\n"
		"--gs-kernel-cl=\"clutmerge\"\n"
		"--gs-kernel-cl-up=\"clutmerge2x2\"\n"},
	// Fix for freeze after leaving the first area.
	{"SLUS-20471", false,
		"--fpu-accurate-range=0x147CC0,0x147EA0\n"},
	// Fixes disappearing models during cutscenes and during gameplay
	{"SLUS-21098", false,
		"--vu0-no-clamping=0\n"
		"--vu1-no-clamping=0\n"
		"--vu0-clamp-operands=1\n"
		"--vu0-clamp-results=1\n"
		"--vu1-clamp-operands=1\n"
		"--vu1-clamp-results=1\n"
		"--cop2-no-clamping=0\n"
		"--cop2-clamp-operands=1\n"
		"--cop2-clamp-results=1\n"},
	// fix coruption lines caused by upscsaler, remember to remove 2x2 that already exist in config
	// choral castle soft lock fix
	// Seems to fix not renedering characters in cut scenes
	{"SLUS-21386", false,
		"--gs-uprender=none\n"
		"--gs-upscale=none\n"
		"--fpu-accurate-range=0x27FFFC,0x27FFFF\n"
		"--fpu-accurate-range=0x2921F4,0x2921F8\n"
		"--fpu-no-clamping=0\n"
		"--vu0-no-clamping=0\n"
		"--vu1-no-clamping=0\n"
		"--cop2-no-clamping=0\n"
		"--fpu-clamp-results=1\n"
		"--vu0-clamp-results=1\n"
		"--vu1-clamp-results=1\n"
		"--cop2-clamp-results=1\n"},
	// fix for substantial slowdown during combat.
	{"SLUS-21629", true,
		"--gs-upscale=point\n"
		"--gs-motion-factor=25\n"
		"--host-audio-latency=0.01\n"
		"--gs-ignore-dirty-page-border=1\n"
		"--gs-kernel-cl=\"h2lpool\"\n"
		"--gs-kernel-cl-up=\"h2lpool2x2\"\n"
		"--gs-h2l-list-opt=1\n"
		"--gs-h2l-accurate-hash=1\n"},
};

inline constexpr KnownGame kKnownScripts[] = {
	{"SCES-52424", false,
R"lua(apiRequest(0.1)	-- request version 0.1 API. Calling apiRequest() is mandatory.

-- Collision detection fix for Stage 3 onwards // Rearranging COP2 instructions that use old results

eeInsnReplace(0x1A3154, 0x4B00682C, 0x48498800)
eeInsnReplace(0x1A3158, 0x4B0C682C, 0x4B00682C)
eeInsnReplace(0x1A3164, 0x48498800, 0x484A8800)
eeInsnReplace(0x1A3168, 0x484A8800, 0x4B0C682C)
)lua"},
	{"SCES-54041", false,
R"lua(apiRequest(0.1)	-- request version 0.1 API. Calling apiRequest() is mandatory.

-- Collision detection fix.

eeInsnReplace(0x131EB4, 0x4B00682C, 0x48498800)
eeInsnReplace(0x131EB8, 0x4B0C682C, 0x4B00682C)
eeInsnReplace(0x131EC4, 0x48498800, 0x484A8800)
eeInsnReplace(0x131EC8, 0x484A8800, 0x4B0C682C)
)lua"},
	{"SCUS-97399", true,
R"lua(apiRequest(2.2) -- to assure we run it on latest emu

local emuObj = getEmuObject()

-- Halo removal. Possibly not needed with patches below. But i left it, as should no harm.
emuObj.SetGsTitleFix( "forceSimpleFetch", "reserved", { texMode=1 } )

-- Force Widescreen on boot, Force hidden Full Framebuffer Progressive Scan at boot,
-- Do similar stuff as PCSX2 aggressive CRC hack, so remove some extensive effects (speedhack)
emuMediaPatch(0x1e1, 12 + 0x40, { 0x27bdfee0 }, { 0x03e00008 })
emuMediaPatch(0x1e1, 12 + 0x44, { 0x7fb300d0 }, { 0x00000000 })
emuMediaPatch(0x28b, 12 + 0x38, { 0x8c86cc90 }, { 0x24060001 })
emuMediaPatch(0x385, 12 + 0x594, { 0x3c013faa }, { 0x3c013fe3 })
emuMediaPatch(0x385, 12 + 0x598, { 0x3421aaab }, { 0x34218e39 })
emuMediaPatch(0x28b, 12 + 0x3c, { 0x8ca7cc94 }, { 0x24070001 })
emuMediaPatch(0x355, 12 + 0x344, { 0xac60cc94 }, { 0xac65cc94 })
emuMediaPatch(0x354, 12 + 0x3e0, { 0x27bdff20 }, { 0x03e00008 })
emuMediaPatch(0x354, 12 + 0x3e4, { 0x3c02002a }, { 0x00000000 })
emuMediaPatch(0x1e8, 12 + 0x1d8, { 0x27bdff40 }, { 0x03e00008 })
emuMediaPatch(0x1e8, 12 + 0x1dc, { 0x00052900 }, { 0x00000000 })
emuMediaPatch(0x1dc, 12 + 0x478, { 0x27bdff50 }, { 0x03e00008 })
emuMediaPatch(0x1dc, 12 + 0x47c, { 0x3c02002a }, { 0x00000000 })
eeInsnReplace(0x29c2b4, 0x00000001, 0x00000000)
)lua"},
	{"SCUS-97481", true,
R"lua(apiRequest(2.2) --make sure we are running latest emu


local emuObj = getEmuObject()
emuObj.SetGsTitleFix( "forceSimpleFetch", "reserved", { texMode=1 } )

-- Wide Screen at boot, 640x448p at boot, speedhack by removing some effects
emuMediaPatch(0x1fc, 12 + 0x6e0, { 0x27bdfee0 }, { 0x03e00008 })
emuMediaPatch(0x1fc, 12 + 0x6e4, { 0x7fb300d0 }, { 0x00000000 })
emuMediaPatch(0x1f8, 12 + 0x720, { 0x27bdff50 }, { 0x03e00008 })
emuMediaPatch(0x1f8, 12 + 0x724, { 0x3c02002d }, { 0x00000000 })
emuMediaPatch(0x2e4, 12 + 0x5b4, { 0x3c04002e }, { 0x24040001 })
emuMediaPatch(0x2e4, 12 + 0x5b8, { 0x8c8486d8 }, { 0x00000000 })
emuMediaPatch(0x40d, 12 + 0x14c, { 0x3c013faa }, { 0x3c013fe3 })
emuMediaPatch(0x40d, 12 + 0x150, { 0x3421aaab }, { 0x34218e39 })
emuMediaPatch(0x3d0, 12 + 0x608, { 0xac4086dc }, { 0xa04986dc })
emuMediaPatch(0x2e4, 12 + 0x5d4, { 0x8ca286dc }, { 0x24020001 })
emuMediaPatch(0x169, 12 + 0x6b0, { 0x27bdff60 }, { 0x03e00008 })
emuMediaPatch(0x169, 12 + 0x6b4, { 0x7fb10080 }, { 0x00000000 })
)lua"},
	{"SLES-50134 SLES-50176 SLES-50177 SLES-50178 SLES-50179", false,
R"lua(apiRequest(0.1)

-- Fix for hang at loading screen

eeInsnReplace(0x1CEF7C, 0x4100FFFF, 0x00000000)
)lua"},
	{"SLES-50196", false,
R"lua(apiRequest(0.1)    -- request version 0.1 API. Calling apiRequest() is mandatory.

-- Turn off mipmapping in game engine. Completely fix flickering, and bad texturing. Don't require "gs-kernel-cl=mipmap"
-- SLES_501.96 only!

eeInsnReplace(0x2A1F80, 0x00000001, 0x00000000)
)lua"},
	{"SLES-51044 SLES-52968", false,
R"lua(apiRequest(0.1)    -- request version 0.1 API. Calling apiRequest() is mandatory.

-- SLES-51044 / SLES-52968 - Fix white parts
-- Major thanks to Maori-Jigglypuff for reversing that

eeInsnReplace(0x2485B8, 0xC6800D18, 0x3C014316)
eeInsnReplace(0x2485CC, 0xE4400000, 0xAC410000)
eeInsnReplace(0x262604, 0xC7809780, 0x3C014316)
eeInsnReplace(0x262618, 0xE4400000, 0xAC410000)
eeInsnReplace(0x2564B8, 0x8F829764, 0x24020000)
)lua"},
	{"SLES-51381 SLUS-20598", false,
R"lua(apiRequest(0.1)

eeInsnReplace(0x230b68, 0x4be503bc, 0x4b0c211c)
eeInsnReplace(0x230b6c, 0x4b0c211c, 0x4be503bc)
eeInsnReplace(0x230b84, 0x4be603bc, 0x4bc0295c)
eeInsnReplace(0x230b88, 0x4bc0295c, 0x4be603bc)
eeInsnReplace(0x230ba0, 0x4be703bc, 0x4bc0319c)
eeInsnReplace(0x230ba4, 0x4bc0319c, 0x4be703bc)
eeInsnReplace(0x230bbc, 0x4be803bc, 0x4bc039dc)
eeInsnReplace(0x230bc0, 0x4bc039dc, 0x4be803bc)
eeInsnReplace(0x230bd8, 0x4be903bc, 0x4bc0421c)
eeInsnReplace(0x230bdc, 0x4bc0421c, 0x4be903bc)
eeInsnReplace(0x230bf4, 0x4bea03bc, 0x4bc04a5c)
eeInsnReplace(0x230bf8, 0x4bc04a5c, 0x4bea03bc)
eeInsnReplace(0x230c10, 0x4beb03bc, 0x4bc0529c)
eeInsnReplace(0x230c14, 0x4bc0529c, 0x4beb03bc)

--Missing textures fix (cop2 rearrange)
)lua"},
	{"SLES-52150", false,
R"lua(apiRequest(0.1)	-- request version 0.1 API. Calling apiRequest() is mandatory.

-- Texture Flickering fix

eeInsnReplace(0x189340, 0x10600020, 0x10000020)
)lua"},
	{"SLES-52725", true,
R"lua(apiRequest(1.0)
local eeObj = getEEObject()
local emuObj = getEmuObject()
local patcher = function()
eeObj.WriteMem32(0x001D78A8,0x100000B4)
end
emuObj.AddVsyncHook(patcher)

-- Fix the horizontal lines after the background
emuObj.SetGsTitleFix( "forceSimpleFetch", "reserved", { texMode=1 } )
)lua"},
	{"SLES-53020", false,
R"lua(apiRequest(0.1) -- request version 0.1 API. Calling apiRequest() is mandatory.

eeInsnReplace(0x10BC88, 0x4BEC682C, 0x48468800)
eeInsnReplace(0x10BC8C, 0x4B8D617D, 0x4bec682c)
eeInsnReplace(0x10BC90, 0x4A6D617C, 0x4b8d617d)
eeInsnReplace(0x10BC98, 0x48468800, 0x4a6d617c)
eeInsnReplace(0x12B2CC, 0x4BEC682C, 0x48468800)
eeInsnReplace(0x12B2D0, 0x4B8D617D, 0x4bec682c)
eeInsnReplace(0x12B2D4, 0x4A6D617C, 0x4b8d617d)
eeInsnReplace(0x12B2DC, 0x48468800, 0x4a6d617c)
eeInsnReplace(0x12B5F4, 0x4BEC682C, 0x48468800)
eeInsnReplace(0x12B5F8, 0x4B8D617D, 0x4bec682c)
eeInsnReplace(0x12B5FC, 0x4A6D617C, 0x4b8d617d)
eeInsnReplace(0x12B604, 0x48468800, 0x4a6d617c)
eeInsnReplace(0x1B0B58, 0x4BEC682C, 0x48468800)
eeInsnReplace(0x1B0B5C, 0x4BED617D, 0x4bec682c)
eeInsnReplace(0x1B0B68, 0x48468800, 0x4b8d617d)
eeInsnReplace(0x1BF5FC, 0x4A0002FF, 0x48588800)
eeInsnReplace(0x1BF60C, 0x48588800, 0x4a0002ff)
eeInsnReplace(0x1BFBB8, 0x4A0002FF, 0x48588800)
eeInsnReplace(0x1BFBC8, 0x48588800, 0x4a0002ff)
eeInsnReplace(0x1BF818, 0x4A0002FF, 0x48588800)
eeInsnReplace(0x1BF828, 0x48588800, 0x4a0002ff)
eeInsnReplace(0x1C017C, 0x4A0002FF, 0x48588800)
eeInsnReplace(0x1C018C, 0x48588800, 0x4a0002ff)
-- Fix for broken interactive door, by rearranging COP2 ops to avoid macflag issue.
)lua"},
	{"SLES-53908", false,
R"lua(apiRequest(0.1)

-- problematic mipmaps

eeInsnReplace(0x1273E8, 0x10600022, 0x10000022)
)lua"},
	{"SLES-54587", false,
R"lua(apiRequest(0.1)

-- SLES-54587

eeInsnReplace(0x11e0f4, 0x0c066a40, 0x00000000)
eeInsnReplace(0x11e0fc, 0x0c08a8d0, 0x00000000)
)lua"},
	{"SLES-54674", false,
R"lua(apiRequest(0.1)

-- Problematic mipmaps

eeInsnReplace(0x129800, 0x10600022, 0x10000022)
)lua"},
	{"SLES-55280", true,
R"lua(apiRequest(2.0)

local gpr = require( "ee-gpr-alias" )
local eeObj = getEEObject()

-- Fix large stretched polygons block view of player characters, based on official patch

local FixPointTable = function()

        local s6 = eeObj.GetGpr(gpr.s6)
        local p5Tbl = eeObj.ReadMem32(s6+0x10)
        local numPts = eeObj.ReadMem32(p5Tbl+0x110)
        local pTbl = 0x1bd6ce0
        for i = 1, numPts do
            local stat = eeObj.ReadMem32(pTbl + 0xc)
            if (stat ~= 0) then
                if (i > 1) then
                    stat = eeObj.ReadMem64(pTbl-0x10)
                    eeObj.WriteMem64(pTbl, stat)
                    stat = 0x0000000080000000
                    eeObj.WriteMem64(pTbl+8, stat)
                else
                    stat = eeObj.ReadMem32(pTbl + 0x1c)
                    if (stat == 0) then
                        stat = eeObj.ReadMem64(pTbl+0x10)
                        eeObj.WriteMem64(pTbl, stat)
                        stat = 0x0000000080000000
                        eeObj.WriteMem64(pTbl+8, stat)
                    else
                        eeObj.WriteMem64(pTbl, 0)
                        eeObj.WriteMem64(pTbl+8, 0x0000000080000000)
                    end
                end
            else
                stat = eeObj.ReadMem32(pTbl + 8)
                if (stat <= 0x8000) then
                    eeObj.WriteMem32(pTbl+8, 0x80000000)
                end
            end
            pTbl = pTbl + 0x10
        end
end

eeObj.AddHook(0x439dc8, 0x008e150180, FixPointTable)
)lua"},
	{"SLPM-65766 SLPM-66051", true,
R"lua(apiRequest(1.0)
local eeObj = getEEObject()
local emuObj = getEmuObject()
local patcher = function()
eeObj.WriteMem32(0x001D79D8,0x100000B4)
end
emuObj.AddVsyncHook(patcher)

-- Fix the horizontal lines after the background
emuObj.SetGsTitleFix( "forceSimpleFetch", "reserved", { texMode=1 } )
)lua"},
	{"SLPS-25525", true,
R"lua(apiRequest(2.0)
local gpr = require( "ee-gpr-alias" )
local eeObj = getEEObject()
-- Fix large stretched polygons block view of player characters, based on official patch
local FixPointTable = function()

        local s6 = eeObj.GetGpr(gpr.s6)
        local p5Tbl = eeObj.ReadMem32(s6+0x10)
        local numPts = eeObj.ReadMem32(p5Tbl+0x110)
        local pTbl = 0x1D2B200
        for i = 1, numPts do
            local stat = eeObj.ReadMem32(pTbl + 0xc)
            if (stat ~= 0) then
                if (i > 1) then
                    stat = eeObj.ReadMem64(pTbl-0x10)
                    eeObj.WriteMem64(pTbl, stat)
                    stat = 0x0000000080000000
                    eeObj.WriteMem64(pTbl+8, stat)
                else
                    stat = eeObj.ReadMem32(pTbl + 0x1c)
                    if (stat == 0) then
                        stat = eeObj.ReadMem64(pTbl+0x10)
                        eeObj.WriteMem64(pTbl, stat)
                        stat = 0x0000000080000000
                        eeObj.WriteMem64(pTbl+8, stat)
                    else
                        eeObj.WriteMem64(pTbl, 0)
                        eeObj.WriteMem64(pTbl+8, 0x0000000080000000)
                    end
                end
            else
                stat = eeObj.ReadMem32(pTbl + 8)
                if (stat <= 0x8000) then
                    eeObj.WriteMem32(pTbl+8, 0x80000000)
                end
            end
            pTbl = pTbl + 0x10
        end
end
eeObj.AddHook(0x3D9DC4, 0x008e150180, FixPointTable)
)lua"},
	{"SLPS-25606", false,
R"lua(apiRequest(0.1)

-- SLPS-25606

eeInsnReplace(0x11e094, 0x0c066804, 0x00000000)
eeInsnReplace(0x11e09c, 0x0c08a654, 0x00000000)
)lua"},
	{"SLPS-25783", true,
R"lua(apiRequest(2.0)

local gpr = require( "ee-gpr-alias" )
local eeObj = getEEObject()

-- Fix large stretched polygons block view of player characters, based on offcial patch

local FixPointTable = function()

        local s6 = eeObj.GetGpr(gpr.s6)
        local p5Tbl = eeObj.ReadMem32(s6+0x10)
        local numPts = eeObj.ReadMem32(p5Tbl+0x110)
        local pTbl = 0x1D47840
        for i = 1, numPts do
            local stat = eeObj.ReadMem32(pTbl + 0xc)
            if (stat ~= 0) then
                if (i > 1) then
                    stat = eeObj.ReadMem64(pTbl-0x10)
                    eeObj.WriteMem64(pTbl, stat)
                    stat = 0x0000000080000000
                    eeObj.WriteMem64(pTbl+8, stat)
                else
                    stat = eeObj.ReadMem32(pTbl + 0x1c)
                    if (stat == 0) then
                        stat = eeObj.ReadMem64(pTbl+0x10)
                        eeObj.WriteMem64(pTbl, stat)
                        stat = 0x0000000080000000
                        eeObj.WriteMem64(pTbl+8, stat)
                    else
                        eeObj.WriteMem64(pTbl, 0)
                        eeObj.WriteMem64(pTbl+8, 0x0000000080000000)
                    end
                end
            else
                stat = eeObj.ReadMem32(pTbl + 8)
                if (stat <= 0x8000) then
                    eeObj.WriteMem32(pTbl+8, 0x80000000)
                end
            end
            pTbl = pTbl + 0x10
        end
end

eeObj.AddHook(0x4F4094, 0x8e150180, FixPointTable)
)lua"},
	{"SLPS-25915", true,
R"lua(apiRequest(2.0)

local gpr = require( "ee-gpr-alias" )
local eeObj = getEEObject()

-- Fix large stretched polygons block view of player characters, based on offcial patch

local FixPointTable = function()

        local s6 = eeObj.GetGpr(gpr.s6)
        local p5Tbl = eeObj.ReadMem32(s6+0x10)
        local numPts = eeObj.ReadMem32(p5Tbl+0x110)
        local pTbl = 0x1F0F150
        for i = 1, numPts do
            local stat = eeObj.ReadMem32(pTbl + 0xc)
            if (stat ~= 0) then
                if (i > 1) then
                    stat = eeObj.ReadMem64(pTbl-0x10)
                    eeObj.WriteMem64(pTbl, stat)
                    stat = 0x0000000080000000
                    eeObj.WriteMem64(pTbl+8, stat)
                else
                    stat = eeObj.ReadMem32(pTbl + 0x1c)
                    if (stat == 0) then
                        stat = eeObj.ReadMem64(pTbl+0x10)
                        eeObj.WriteMem64(pTbl, stat)
                        stat = 0x0000000080000000
                        eeObj.WriteMem64(pTbl+8, stat)
                    else
                        eeObj.WriteMem64(pTbl, 0)
                        eeObj.WriteMem64(pTbl+8, 0x0000000080000000)
                    end
                end
            else
                stat = eeObj.ReadMem32(pTbl + 8)
                if (stat <= 0x8000) then
                    eeObj.WriteMem32(pTbl+8, 0x80000000)
                end
            end
            pTbl = pTbl + 0x10
        end
end

eeObj.AddHook(0x4E78D4, 0x8e150180, FixPointTable)
)lua"},
	{"SLPS-25983", true,
R"lua(apiRequest(2.0)

local gpr = require( "ee-gpr-alias" )
local eeObj = getEEObject()

-- Fix large stretched polygons block view of player characters, based on official config

local FixPointTable = function()

        local s6 = eeObj.GetGpr(gpr.s6)
        local p5Tbl = eeObj.ReadMem32(s6+0x10)
        local numPts = eeObj.ReadMem32(p5Tbl+0x110)
        local pTbl = 0x1E3C4D0
        for i = 1, numPts do
            local stat = eeObj.ReadMem32(pTbl + 0xc)
            if (stat ~= 0) then
                if (i > 1) then
                    stat = eeObj.ReadMem64(pTbl-0x10)
                    eeObj.WriteMem64(pTbl, stat)
                    stat = 0x0000000080000000
                    eeObj.WriteMem64(pTbl+8, stat)
                else
                    stat = eeObj.ReadMem32(pTbl + 0x1c)
                    if (stat == 0) then
                        stat = eeObj.ReadMem64(pTbl+0x10)
                        eeObj.WriteMem64(pTbl, stat)
                        stat = 0x0000000080000000
                        eeObj.WriteMem64(pTbl+8, stat)
                    else
                        eeObj.WriteMem64(pTbl, 0)
                        eeObj.WriteMem64(pTbl+8, 0x0000000080000000)
                    end
                end
            else
                stat = eeObj.ReadMem32(pTbl + 8)
                if (stat <= 0x8000) then
                    eeObj.WriteMem32(pTbl+8, 0x80000000)
                end
            end
            pTbl = pTbl + 0x10
        end
end

eeObj.AddHook(0x41E934, 0x8e150180, FixPointTable)
)lua"},
	{"SLUS-20064", false,
R"lua(apiRequest(0.1)

-- Fix for hang at loading screen

eeInsnReplace(0x1CF3CC, 0x4100FFFF, 0x00000000)
)lua"},
	{"SLUS-20071", false,
R"lua(apiRequest(0.1)

-- Fix hang, fix music, and sounds effects

emuMediaPatch(0x186A71, 12 + 0x7e4, { 0x2404002b }, { 0x27c40010 })
emuMediaPatch(0x186A71, 12 + 0x7e8, { 0x0c0032b3 }, { 0x0c0032b7 })
emuMediaPatch(0x186A71, 12 + 0x7ec, { 0x27c50010 }, { 0x00000000 })
emuMediaPatch(0x186A71, 12 + 0x5e8, { 0x27bdfff0 }, { 0x03e00008 })
emuMediaPatch(0x186A71, 12 + 0x5ec, { 0xafbe0008 }, { 0x00000000 })
emuMediaPatch(0x186A7B, 12 + 0x6fc, { 0x27bdfff0 }, { 0x03e00008 })
emuMediaPatch(0x186A7B, 12 + 0x700, { 0xafbe0008 }, { 0x00000000 })
emuMediaPatch(0x186A85, 12 + 0x164, { 0x27bdfff0 }, { 0x03e00008 })
emuMediaPatch(0x186A85, 12 + 0x168, { 0xafbe0008 }, { 0x00000000 })
emuMediaPatch(0x186A85, 12 + 0x10c, { 0x27bdfff0 }, { 0x03e00008 })
emuMediaPatch(0x186A85, 12 + 0x110, { 0xafbe0008 }, { 0x00000000 })
emuMediaPatch(0x186A85, 12 + 0x1bc, { 0x27bdfff0 }, { 0x03e00008 })
emuMediaPatch(0x186A85, 12 + 0x1c0, { 0xafbe0008 }, { 0x00000000 })
emuMediaPatch(0x186A86, 12 + 0x7f0, { 0x27bdfff0 }, { 0x03e00008 })
emuMediaPatch(0x186A86, 12 + 0x7f4, { 0xafbe0008 }, { 0x00000000 })
emuMediaPatch(0x186C38, 12 + 0x6ec, { 0x24060001 }, { 0x24060000 })
)lua"},
	{"SLUS-20497", false,
R"lua(apiRequest(0.1)    -- request version 0.1 API. Calling apiRequest() is mandatory.

-- SLUS_204.97 - Fix white parts
-- Major thanks to Maori-Jigglypuff for reversing that

eeInsnReplace(0x2485A8, 0xC6800D18, 0x3C014316)
eeInsnReplace(0x2485BC, 0xE4400000, 0xAC410000)
eeInsnReplace(0x2625F4, 0xC7809780, 0x3C014316)
eeInsnReplace(0x262608, 0xE4400000, 0xAC410000)
eeInsnReplace(0x2564A8, 0x8F829764, 0x24020000)
)lua"},
	{"SLUS-20721", false,
R"lua(apiRequest(0.1)    -- request version 0.1 API. Calling apiRequest() is mandatory.

-- Divide $v0 value by 8 before copying it to CMSAR0
-- sra $v0, 3, this time we are losing one nop on cop2. Can be important.

eeInsnReplace(0x2DDB4C, 0x48C2D801, 0x000210C3)
eeInsnReplace(0x2DDB50, 0x4A0002FF, 0x48C2D801)
eeInsnReplace(0x2DDBC4, 0x48C2D801, 0x000210C3)
eeInsnReplace(0x2DDBC8, 0x4A0002FF, 0x48C2D801)
eeInsnReplace(0x313C30, 0x48C2D801, 0x000210C3)
eeInsnReplace(0x313C34, 0x4A0002FF, 0x48C2D801)
eeInsnReplace(0x3144FC, 0x48C2D801, 0x000210C3)
eeInsnReplace(0x314500, 0x4A0002FF, 0x48C2D801)
eeInsnReplace(0x314E04, 0x48C2D801, 0x000210C3)
eeInsnReplace(0x314E08, 0x4A0002FF, 0x48C2D801)
eeInsnReplace(0x31570C, 0x48C2D801, 0x000210C3)
eeInsnReplace(0x315710, 0x4A0002FF, 0x48C2D801)
eeInsnReplace(0x315FFC, 0x48C2D801, 0x000210C3)
eeInsnReplace(0x316000, 0x4A0002FF, 0x48C2D801)
eeInsnReplace(0x3168EC, 0x48C2D801, 0x000210C3)
eeInsnReplace(0x3168F0, 0x4A0002FF, 0x48C2D801)
eeInsnReplace(0x31724C, 0x48C2D801, 0x000210C3)
eeInsnReplace(0x317250, 0x4A0002FF, 0x48C2D801)
eeInsnReplace(0x317B74, 0x48C2D801, 0x000210C3)
eeInsnReplace(0x317B78, 0x4A0002FF, 0x48C2D801)
eeInsnReplace(0x318430, 0x48C2D801, 0x000210C3)
eeInsnReplace(0x318434, 0x4A0002FF, 0x48C2D801)
eeInsnReplace(0x318D54, 0x48C2D801, 0x000210C3)
eeInsnReplace(0x318D58, 0x4A0002FF, 0x48C2D801)
eeInsnReplace(0x319AA0, 0x48C2D801, 0x000210C3)
eeInsnReplace(0x319AA4, 0x4A0002FF, 0x48C2D801)
eeInsnReplace(0x31A8D4, 0x48C2D801, 0x000210C3)
eeInsnReplace(0x31A8D8, 0x4A0002FF, 0x48C2D801)
eeInsnReplace(0x31B7A4, 0x48C2D801, 0x000210C3)
eeInsnReplace(0x31B7A8, 0x4A0002FF, 0x48C2D801)
)lua"},
	{"SLUS-20773", false,
R"lua(apiRequest(0.1)    -- request version 0.1 API. Calling apiRequest() is mandatory.

-- Texture Flickering fix

eeInsnReplace(0x188F50, 0x10600020, 0x10000020)
)lua"},
	{"SLUS-20851", false,
R"lua(apiRequest(0.1)	-- request version 0.1 API. Calling apiRequest() is mandatory.

-- Collision detection fix for Stage 3 onwards // Rearranging COP2 instructions that use old results

eeInsnReplace(0x1A3B94, 0x4B00682C, 0x48498800)
eeInsnReplace(0x1A3B98, 0x4B0C682C, 0x4B00682C)
eeInsnReplace(0x1A3BA4, 0x48498800, 0x484A8800)
eeInsnReplace(0x1A3BA8, 0x484A8800, 0x4B0C682C)
)lua"},
	{"SLUS-21062", true,
R"lua(apiRequest(1.0)
local eeObj = getEEObject()
local emuObj = getEmuObject()
local patcher = function()
eeObj.WriteMem32(0x006758a8,0x03e42000)
eeObj.WriteMem32(0x006758b8,0x800026fc)
end
emuObj.AddVsyncHook(patcher)

-- fix for loading screen hang.
)lua"},
	{"SLUS-21065", true,
R"lua(apiRequest(1.0)
local eeObj = getEEObject()
local emuObj = getEmuObject()
local patcher = function()
eeObj.WriteMem32(0x001D77C8,0x100000B4)
end
emuObj.AddVsyncHook(patcher)

--Speed Fix
)lua"},
	{"SLUS-21203", false,
R"lua(apiRequest(0.1)    -- request version 0.1 API. Calling apiRequest() is mandatory.

-- Texture Flickering fix

eeInsnReplace(0x127390, 0x10600022, 0x10000022)
)lua"},
	{"SLUS-21307", false,
R"lua(apiRequest(0.1)

eeInsnReplace(0x2feb80, 0x27bdff70, 0x27bdfee0)
eeInsnReplace(0x2febbc, 0x27bd0090, 0x27bd0120)

-- fix for company logo freeze.
)lua"},
	{"SLUS-21346", false,
R"lua(apiRequest(0.1)	-- request version 0.1 API. Calling apiRequest() is mandatory.

-- Collision detection fix.

eeInsnReplace(0x131EBC, 0x4B00682C, 0x48498800)
eeInsnReplace(0x131EC0, 0x4B0C682C, 0x4B00682C)
eeInsnReplace(0x131ECC, 0x48498800, 0x484A8800)
eeInsnReplace(0x131ED0, 0x484A8800, 0x4B0C682C)
)lua"},
	{"SLUS-21501", false,
R"lua(apiRequest(0.1)

-- SLUS-21501

eeInsnReplace(0x11e104, 0x0c066a5c, 0x00000000)
eeInsnReplace(0x11e10c, 0x0c08a8ec, 0x00000000)
)lua"},
	{"SLUS-21555", false,
R"lua(apiRequest(0.1)    -- request version 0.1 API. Calling apiRequest() is mandatory.

-- Texture Flickering fix

eeInsnReplace(0x1297C0, 0x10600022, 0x10000022)
)lua"},
};

} // namespace orbislink::fpkg
