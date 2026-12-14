#pragma once

#include <string>
#include <Geode/DefaultInclude.hpp>
#include <asp/fs.hpp>

namespace cc {
    geode::Result<std::string> parseCompressedCCFile(asp::fs::PathView path);
}
