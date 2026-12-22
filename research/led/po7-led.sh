#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 arn-c0de <arn-c0de@protonmail.com>
# Control the six chassis-lighting areas of an Acer Predator Orion PO7-640.
# The wire format was determined by testing on the hardware, and the
# "off" command was verified on real PO7-640 hardware on 2026-08-15.

set -euo pipefail

CALL=${PO7_CALL:-/sys/kernel/debug/po7probe/call}
DRY_RUN=0
ZONE_MASKS=(01 02 04 08 10 20)
DEFAULT_COLOR=00aec7

usage() {
	cat <<'EOF'
Usage: po7-led.sh [--dry-run] COMMAND [ARGUMENTS]

Commands:
  off [all|0..5]                         switch chassis LEDs off
  on [all|0..5]                          restore Acer's default lighting
  color RRGGBB [all|0..5]                set an area's RGB colour
  effect ID [all|0..5] [SPEED [DURATION [TYPE]]]
                                           enable a firmware effect
  status [all|0..5]                      show raw behaviour and RGB state
  effects                                list known effect IDs/classes
  zones                                  list area indices and masks

Options:
  --dry-run                              print WMI calls, do not send them

The area-to-case-part names are not mapped yet. Use "status" and test one
area at a time. Commands that write require po7probe loaded with allow_write=1
and root privileges (for example: sudo make -C ../probe load-rw).
EOF
}

die() { printf 'po7-led: %s\n' "$*" >&2; exit 1; }

is_byte() {
	[[ $1 =~ ^[0-9]{1,3}$ ]] && (( 10#$1 >= 0 && 10#$1 <= 255 ))
}

# Callers resolve this into a variable rather than piping it into a loop:
# inside a process substitution die() would only end that subshell, and the
# script would carry on and exit 0 after refusing the argument.
zone_indices() {
	case ${1:-all} in
		all) printf '%s\n' 0 1 2 3 4 5 ;;
		[0-5]) printf '%s\n' "$1" ;;
		*) die "area must be 'all' or an index from 0 to 5" ;;
	esac
}

ensure_interface() {
	(( DRY_RUN )) && return
	[[ -e $CALL ]] || die "$CALL is missing; load ../probe/po7probe.ko first"
	[[ -w $CALL ]] || die "$CALL is not writable; run this command as root"
}

wmi_call() {
	local method=$1 length=$2 payload=$3
	if (( DRY_RUN )); then
		printf '%s %s %s\n' "$method" "$length" "$payload"
		return
	fi
	printf '%s %s %s\n' "$method" "$length" "$payload" > "$CALL"
	cat "$CALL"
}

# SetGamingLedBehavior input:
#   u64: u16 area_mask, u8 status, u16 (effect | 0x0700),
#        u8 speed, u8 duration, u8 type
#   u16: reserved = 0
set_behavior() {
	local index=$1 status=$2 effect=$3 speed=$4 duration=$5 type=$6 mask
	mask=${ZONE_MASKS[$index]}
	wmi_call 5 10 "${mask}00$(printf '%02x%02x07%02x%02x%02x0000' \
		"$status" "$effect" "$speed" "$duration" "$type")"
}

set_rgb() {
	local index=$1 rgb=$2 mask r g b
	mask=${ZONE_MASKS[$index]}
	r=${rgb:0:2}; g=${rgb:2:2}; b=${rgb:4:2}
	wmi_call 7 8 "${mask}00${r}${g}${b}000000"
}

normalize_effect_fields() {
	local effect=$1 speed=$2 duration=$3 type=$4
	case $effect in
		0|4|5|10|11|12|13|14|16|18) speed=0; duration=0; type=0 ;;
		6|7|8)                 type=0 ;;
		15|17)                 speed=0; duration=0 ;;
		19|20)                 type=1 ;;
		1|2|3|9)               : ;;
		*) die "effect $effect is not supported" ;;
	esac
	printf '%s %s %s\n' "$speed" "$duration" "$type"
}

# Bit sets returned by GetLightingPatternArea (method 4) on this PO7-640.
effect_supported() {
	local index=$1 effect=$2 bits
	case $index in
		0) bits=$((0x0387ff)) ;;
		1) bits=$((0x1c7c0f)) ;;
		2|3|4|5) bits=$((0x007c0f)) ;;
	esac
	(( (bits >> effect) & 1 ))
}

show_effects() {
	cat <<'EOF'
ID(s)          Parameters used
0           none (default for areas 1..5; likely static)
4,5,16      none
1,2,3,9     speed, duration, type
6,7,8       speed, duration
10..14,18   none
15,17       type
19,20       random/type forced to 1

Area 0 supports 0..10 and 15..17. Area 1 supports 0..3, 10..14 and
18..20. Areas 2..5 support 0..3 and 10..14. Human-readable names are not
assigned here until each ID is visually verified.
EOF
}

show_zones() {
	local i
	printf 'Area  Mask\n'
	for i in 0 1 2 3 4 5; do
		printf '%-5s 0x%s\n' "$i" "${ZONE_MASKS[$i]}"
	done
}

(( $# )) || { usage; exit 1; }
if [[ $1 == --dry-run ]]; then
	DRY_RUN=1
	shift
	(( $# )) || { usage; exit 1; }
fi

command=$1
shift

case $command in
	off)
		(( $# <= 1 )) || die "off accepts at most one area"
		indices=$(zone_indices "${1:-all}") || exit 1
		ensure_interface
		for index in $indices; do
			# Preserve Acer's shipped effect profile while changing status to 0.
			if (( index == 0 )); then
				set_behavior "$index" 0 1 5 5 0
			else
				set_behavior "$index" 0 0 0 0 0
			fi
		done
		;;
	on)
		(( $# <= 1 )) || die "on accepts at most one area"
		indices=$(zone_indices "${1:-all}") || exit 1
		ensure_interface
		for index in $indices; do
			if (( index == 0 )); then
				set_behavior "$index" 1 1 5 5 0
			else
				set_behavior "$index" 1 0 0 0 0
			fi
			set_rgb "$index" "$DEFAULT_COLOR"
		done
		;;
	color)
		(( $# >= 1 && $# <= 2 )) || die "usage: color RRGGBB [all|0..5]"
		rgb=${1#\#}
		[[ $rgb =~ ^[[:xdigit:]]{6}$ ]] || die "colour must be six hex digits (RRGGBB)"
		rgb=${rgb,,}
		indices=$(zone_indices "${2:-all}") || exit 1
		ensure_interface
		for index in $indices; do
			set_rgb "$index" "$rgb"
		done
		;;
	effect)
		(( $# >= 1 && $# <= 5 )) || die "usage: effect ID [all|0..5] [SPEED [DURATION [TYPE]]]"
		effect=$1; area=${2:-all}; speed=${3:-5}; duration=${4:-5}; type=${5:-0}
		is_byte "$effect" || die "effect must be a decimal byte (0..255)"
		is_byte "$speed" || die "speed must be a decimal byte (0..255)"
		is_byte "$duration" || die "duration must be a decimal byte (0..255)"
		is_byte "$type" || die "type must be a decimal byte (0..255)"
		read -r speed duration type < <(normalize_effect_fields \
			"$((10#$effect))" "$((10#$speed))" "$((10#$duration))" "$((10#$type))")
		indices=$(zone_indices "$area") || exit 1
		ensure_interface
		for index in $indices; do
			effect_supported "$index" "$((10#$effect))" ||
				die "effect $effect is not supported by area $index"
			set_behavior "$index" 1 "$((10#$effect))" "$speed" "$duration" "$type"
		done
		;;
	status)
		(( $# <= 1 )) || die "status accepts at most one area"
		indices=$(zone_indices "${1:-all}") || exit 1
		ensure_interface
		for index in $indices; do
			mask=${ZONE_MASKS[$index]}
			printf 'area %s (mask 0x%s) behavior: ' "$index" "$mask"
			wmi_call 6 8 "${mask}00000000000000"
			printf 'area %s (mask 0x%s) rgb:      ' "$index" "$mask"
			wmi_call 8 4 "${mask}000000"
		done
		;;
	effects) (( $# == 0 )) || die "effects takes no arguments"; show_effects ;;
	zones)   (( $# == 0 )) || die "zones takes no arguments"; show_zones ;;
	-h|--help|help) usage ;;
	*) die "unknown command '$command'; use --help" ;;
esac
