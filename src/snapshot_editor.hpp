#pragma once

/** Pull from Editor (item 10): snapshots of the editor's current table. The editor is only read. */

#include "snapshot.hpp"

/** A snapshot of the editor's table (see snap::capture). As heard by default: after each wave's effects. */
bool editorCapture(snap::Scope scope, snap::Representation representation, const std::string &name, snap::Snapshot *out,
	std::vector<snap::Issue> *issues);

/** The same waves taken again from the editor as it is now (see snap::refresh) */
bool editorRefresh(const snap::Snapshot &old, snap::Snapshot *out, std::vector<snap::Issue> *issues);
