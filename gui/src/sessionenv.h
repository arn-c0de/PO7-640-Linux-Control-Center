/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 arn-c0de <arn-c0de@protonmail.com> */
/*
 * Hand-over of the graphical session to a program started through pkexec.
 *
 * pkexec scrubs the environment, so the launcher has to pass DISPLAY and its
 * relatives on. It used to do that with "pkexec env NAME=VALUE... po7cc",
 * which made /usr/bin/env the program polkit authorises and let the caller
 * set any variable at all for a root process - LD_PRELOAD included, had the
 * launcher's list ever been bypassed.
 *
 * Instead the launcher passes "--session-env NAME=VALUE" arguments and this
 * code, running in the privileged process, decides what it accepts: a fixed
 * list of names, and values that look like what those variables hold.
 */
#pragma once

#include <QByteArray>
#include <QList>

namespace SessionEnv {

/* True when the launcher may hand this variable over at all. */
bool isAllowedName(const QByteArray &name);

/* True when NAME=VALUE names an accepted variable with a plausible value. */
bool accept(const QByteArray &assignment, QByteArray *name, QByteArray *value);

/*
 * Removes every "--session-env X" pair from the argument list and applies
 * the accepted ones to the environment. Rejected ones are reported on stderr
 * and otherwise ignored. Returns the remaining arguments.
 */
QList<QByteArray> consume(const QList<QByteArray> &arguments);

}
