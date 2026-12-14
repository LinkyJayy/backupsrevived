#include "ParseCC.hpp"
#include <Geode/DefaultInclude.hpp>
#include <Geode/utils/file.hpp>
#include <Geode/cocos/support/zip_support/ZipUtils.h>

using namespace geode::prelude;

Result<std::string> cc::parseCompressedCCFile(asp::fs::PathView path) {
    auto readRes = file::readBinary(path);
    if (!readRes) {
        return Err("Unable to read file: {}", readRes.unwrapErr());
    }
    auto data = std::move(readRes).unwrap();
    if (data.empty()) {
        return Err("File is empty");
    }
    return Ok(ZipUtils::decompressString2(data.data(), true, static_cast<int>(data.size()), 11));
}
