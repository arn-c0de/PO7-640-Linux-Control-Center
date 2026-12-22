# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 arn-c0de <arn-c0de@protonmail.com>
MODULE := predator_orion
include ../mk/kmod.mk

load: all
	-rmmod $(MODULE) 2>/dev/null
	insmod ./$(MODULE).ko

.PHONY: load
