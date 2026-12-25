#pragma once

#include <QSettings>
#include <QString>
#include <QStringList>

namespace PlasmaLyrics {

// DESIGN.md decision 67. QSettings' INI backend cannot store a size-0
// QStringList: it round-trips as the literal `@Invalid()`, which reads back with
// contains(key) == true but an *invalid* QVariant, so "set to nothing" cannot be
// told apart from "never written" by the key's own value. StringListSetting
// pairs the key with a second boolean key that records "the user set this to
// nothing" explicitly.
struct StringListSetting {
    QString key;             // e.g. "players/blacklist"
    QString explicitEmptyKey; // e.g. "players/blacklistEmpty"
};

// Three-state read used for settings where empty is a legitimate, distinct
// user intent (players/blacklist, filter/musicUrlPrefixes):
//   - key holds a valid value (even one written by hand) -> that value
//     with blank/whitespace-only entries dropped, regardless of the
//     marker -- what the user just typed under `key` wins over a
//     possibly-stale marker;
//   - otherwise, explicitEmptyKey == true -> QStringList() (explicitly
//     emptied by the user);
//   - otherwise (key absent, or a leftover-invalid literal with no marker)
//     -> defaultValue.
//
// The marker is stickier than `key` itself: hand-deleting `key` alone does not
// restore the default while explicitEmptyKey == true. That takes deleting the
// `xxxEmpty` line.
//
// A bare hand-written `key=` is NOT the sanctioned way to write "nothing
// configured": it parses as one valid empty-string element, which a caller
// matching with QString::startsWith() would treat as matching every string.
// Dropping blank entries makes it read as empty anyway, and the next save
// through this module normalizes it to the marker form.
QStringList readStringListOrEmpty(const QSettings &settings, const StringListSetting &setting,
                                   const QStringList &defaultValue);

// Persists `value` for the read semantics above. A non-empty list is
// written normally and the marker cleared; an empty list removes the
// primary key -- never writing the literal `@Invalid()` -- and sets the
// marker so a later read reports "explicitly empty" rather than "unset".
void writeStringListOrEmpty(QSettings &settings, const StringListSetting &setting,
                             const QStringList &value);

// One-time, idempotent cleanup: a key still holding the literal `@Invalid()`
// (written by versions that saved an empty QStringList directly) is removed so
// the built-in default resumes applying. Not a general truth about every
// leftover `@Invalid()`: for players/blacklist the user asked for the default
// back, for filter/musicUrlPrefixes the choice is unobservable (DESIGN.md
// decision 67); see migrateLegacyInvalidEntryToExplicitEmpty() for the other
// case. A key holding any valid value, or already absent, is left untouched.
// Returns true if the file was changed.
bool migrateLegacyInvalidEntry(QSettings &settings, const QString &key);

// Same trigger as migrateLegacyInvalidEntry(), but migrates to "explicitly
// empty" instead of "unset". Used for filter/platforms, where `@Invalid()` comes
// from the user unchecking both platforms and so records a real choice (DESIGN.md
// decision 67). Not because of the widget type: read with a plain
// .value(key, default), `@Invalid()` gives an empty list that any unrelated save
// writes back, for a checkbox pair exactly as for a text field. Removes the key
// and sets setting.explicitEmptyKey to true. A key holding any valid value, or
// already absent, is left untouched, including the marker. Returns true if the
// file was changed. Idempotent.
bool migrateLegacyInvalidEntryToExplicitEmpty(QSettings &settings, const StringListSetting &setting);

// providers/order and providers/enabled treat empty as "use the built-in
// default" and need no marker, but must not write `@Invalid()` either. Their
// *readers* do not treat "key absent" the same way, though, so an empty write
// needs a different substitute for each:
enum class EmptyStringListPolicy {
    // The reader (Config::providerOrder()) falls back to its built-in
    // default identically whether the key is absent or present-but-empty,
    // so removing the key on an empty write is safe.
    RemoveKey,
    // The reader (Config::enabledProviderOrder()) branches on
    // contains(key): absent means "everything providers/order lists is
    // enabled", present-but-drained means "fall back to the built-in
    // default". Removing the key on empty would silently switch to the
    // first branch instead of the second. Writing a single blank element
    // keeps contains() == true without ever writing `@Invalid()`; every
    // known reader of this key already discards blank/whitespace entries,
    // so the observable result is unchanged.
    KeepPresentAsBlank,
};
void writeStringListNoInvalid(QSettings &settings, const QString &key, const QStringList &value,
                               EmptyStringListPolicy policy);

} // namespace PlasmaLyrics
