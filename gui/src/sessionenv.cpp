/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Copyright (C) 2026 arn-c0de <arn-c0de@protonmail.com> */
#include "sessionenv.h"

#include <cstdio>

namespace {

enum class Kind { Display, Path, Token };

struct Allowed {
	const char *name;
	Kind kind;
};

/*
 * XDG_CURRENT_DESKTOP and QT_QPA_PLATFORMTHEME are left out on purpose. Both
 * can make Qt load its GTK 3 theme, and GTK loads whatever modules the
 * display's XSETTINGS name, by absolute path - so any client of the user's
 * session could run code in this root process.
 */
const Allowed kAllowed[] = {
	{ "DISPLAY",              Kind::Display },
	{ "WAYLAND_DISPLAY",      Kind::Display },
	{ "XAUTHORITY",           Kind::Path },
	{ "XDG_RUNTIME_DIR",      Kind::Path },
	{ "XDG_SESSION_TYPE",     Kind::Token },
	{ "QT_QPA_PLATFORM",      Kind::Token },
};

constexpr int kMaxValue = 4096;

bool isAlnum(char c)
{
	return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') ||
	       (c >= 'A' && c <= 'Z');
}

bool plausible(Kind kind, const QByteArray &value)
{
	if (value.isEmpty() || value.size() > kMaxValue)
		return false;

	for (char c : value)
		if (static_cast<unsigned char>(c) < 0x20 || c == 0x7f)
			return false;

	switch (kind) {
	case Kind::Path:
		/* Absolute, and nothing that walks back up. */
		return value.startsWith('/') && !value.contains("/../") &&
		       !value.endsWith("/..");

	case Kind::Display:
		/* ":0", "host:0.0", "wayland-1", or a socket path. */
		for (char c : value)
			if (!isAlnum(c) && c != ':' && c != '.' && c != '-' &&
			    c != '_' && c != '/')
				return false;
		return !value.contains("..");

	case Kind::Token:
		/*
		 * Plain names and fallback lists of them ("wayland;xcb"). No
		 * colon: a platform name can carry plugin arguments after one,
		 * and those are not something to take from the caller.
		 */
		for (char c : value)
			if (!isAlnum(c) && c != '-' && c != '_' && c != ';')
				return false;
		return true;
	}
	return false;
}

}

bool SessionEnv::isAllowedName(const QByteArray &name)
{
	for (const Allowed &allowed : kAllowed)
		if (name == allowed.name)
			return true;
	return false;
}

bool SessionEnv::accept(const QByteArray &assignment, QByteArray *name,
			QByteArray *value)
{
	const int eq = assignment.indexOf('=');
	if (eq <= 0)
		return false;

	const QByteArray n = assignment.left(eq);
	const QByteArray v = assignment.mid(eq + 1);

	for (const Allowed &allowed : kAllowed) {
		if (n != allowed.name)
			continue;
		if (!plausible(allowed.kind, v))
			return false;
		if (name)
			*name = n;
		if (value)
			*value = v;
		return true;
	}
	return false;
}

QList<QByteArray> SessionEnv::consume(const QList<QByteArray> &arguments)
{
	QList<QByteArray> rest;

	for (int i = 0; i < arguments.size(); ++i) {
		if (i == 0 || arguments[i] != "--session-env") {
			rest.append(arguments[i]);
			continue;
		}
		if (++i >= arguments.size()) {
			std::fputs("po7cc: --session-env needs NAME=VALUE\n", stderr);
			break;
		}

		QByteArray name, value;
		if (accept(arguments[i], &name, &value)) {
			qputenv(name.constData(), value);
		} else {
			/* The value is not echoed: it is what was refused. */
			const int eq = arguments[i].indexOf('=');
			std::fprintf(stderr,
				     "po7cc: session variable '%s' not accepted, ignored\n",
				     arguments[i].left(eq < 0 ? 64 : qMin(eq, 64)).constData());
		}
	}
	return rest;
}
