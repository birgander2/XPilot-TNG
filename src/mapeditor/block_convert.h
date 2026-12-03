#pragma once

#include <string>

namespace xpe {

// Converts a block based map (.xp text) into xp2 XML, the same way
// tools/xp2convert.py does it without --union (which in turn mirrors what the
// server does when it loads a block map).  Returns false and sets `error` if
// the text is no usable block map.
bool ConvertBlockMap(const std::string& text, std::string& xml, std::string& error);

} // namespace xpe
