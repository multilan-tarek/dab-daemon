#ifndef DAB_DBUS_TEXT_H
#define DAB_DBUS_TEXT_H

#include <string>
#include <string_view>

// Keep valid UTF-8 bytes unchanged; D-Bus cannot carry NUL or malformed UTF-8.
// This is an export view only, never an internal object-identity conversion.
std::string make_dbus_text(std::string_view input);

#endif // DAB_DBUS_TEXT_H
