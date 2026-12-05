// Does what was copied look like a secret? Checked on this PC only, as it is copied.
#pragma once
#include <QString>

namespace sensitive {
// empty if it looks harmless, else what it looks like, in words: "a private key", "a card number", "a password"…
QString check(const QString& text);
bool luhn(const QString& digits);
}  // namespace sensitive
