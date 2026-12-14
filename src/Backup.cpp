#include <pugixml.hpp>
#include "Backup.hpp"
#include "ParseCC.hpp"
#include <Geode/utils/JsonValidation.hpp>
#include <Geode/utils/file.hpp>
#include <matjson/std.hpp>
#include <Geode/loader/Dirs.hpp>
#include <Geode/loader/Mod.hpp>
#include <fmt/chrono.h>

// Thanks Globed devs
// this is to ensure we are using pugixml v1.15 or whatever
static_assert(std::is_trivially_destructible_v<pugi::xml_node>);

matjson::Value matjson::Serialize<BackupMetadata>::toJson(BackupMetadata const& info) {
    return matjson::makeObject({
        { "name", info.name },
        { "user", info.user },
        { "time", std::chrono::duration_cast<std::chrono::hours>(info.time.time_since_epoch()).count() },
    });
}
Result<BackupMetadata> matjson::Serialize<BackupMetadata>::fromJson(matjson::Value const& value) {
    auto info = BackupMetadata();
    auto json = checkJson(value, "BackupMetadata");
    json.has("name").into(info.name);
    json.needs("user").into(info.user);
    int time;
    json.needs("time").into(time);
    info.time = Time(std::chrono::hours(time));
    return json.ok(info);
}

static Time getWriteTime(asp::fs::Path const& path) {
    if (auto meta = asp::fs::metadata(path)) {
        if (auto mod = meta.unwrap().modifiedAt) {
            return Clock::from_time_t(mod->to_time_t());
        }
    }
    return Clock::now();
}

static std::string formatDirName(Time time) {
    try {
        // fmt::format uses exceptions :sob:
        return fmt::format("{:%Y-%m-%d_%H-%M}", time);
    }
    catch(...) {
        return "unktime";
    }
}

static asp::fs::Path findFreeDirName(asp::fs::Path const& parent, std::string const& dirname) {
    std::string findname = dirname;
    size_t num = 0;
    while ((parent / findname).exists()) {
        findname = dirname + "-" + std::to_string(num);
        num += 1;
    }
    return parent / findname;
}

static asp::fs::Path getGameSaveDir() {
#ifdef GEODE_IS_IOS
    auto dir = dirs::getSaveDir();
    if (auto parent = dir.parent()) {
        return parent->toPath();
    }
    return dir;
#else
    return dirs::getSaveDir();
#endif
}

Backup::Backup(asp::fs::Path const& path) : m_path(path) {
    if (auto meta = file::readFromJson<BackupMetadata>(path / "metadata.json")) {
        m_meta = *meta;
    }
    // Fix corrupt metadata
    else {
        m_meta = BackupMetadata(getWriteTime(path));
        (void)file::writeToJson(path / "metadata.json", m_meta);
    }
    if ((path / "auto-remove.txt").exists()) {
        m_autoRemoveOrder = 0;
    }
    this->autorelease();
}

Result<> Backup::migrate(asp::fs::Path const& backupsDir, asp::fs::Path const& existingDir) {
    if (auto res = file::createDirectoryAll(backupsDir); !res) {
        return Err("Unable to create backups directory: {}", res.unwrapErr());
    }

    // Try to infer backup creation date from folder write time
    auto time = getWriteTime(existingDir);
    auto dir = findFreeDirName(backupsDir, formatDirName(time));

    if (auto res = asp::fs::move(existingDir, dir); !res) {
        return Err("Unable to migrate backup: {}", res.unwrapErr());
    }
    // Save metadata
    if (auto res = file::writeToJson(dir / "metadata.json", BackupMetadata(time)); !res) {
        return Err("Unable to save backup metadata: {}", res.unwrapErr());
    }

    return Ok();
}

bool Backup::isBackup(asp::fs::Path const& path) {
    return
        (path / "CCGameManager.dat").exists() ||
        (path / "CCLocalLevels.dat").exists();
}

asp::fs::Path Backup::getPath() const {
    return m_path;
}
Time Backup::getTime() const {
    return m_meta.time;
}
std::string Backup::getUser() const {
    return m_meta.user;
}
std::chrono::hours Backup::getTimeSince() const {
    return std::chrono::duration_cast<std::chrono::hours>(Clock::now() - m_meta.time);
}
bool Backup::hasLocalLevels() const {
    return (m_path / "CCLocalLevels.dat").exists();
}
bool Backup::hasGameManager() const {
    return (m_path / "CCGameManager.dat").exists();
}

bool Backup::isAutoRemove() const {
    return m_autoRemoveOrder.has_value();
}
std::optional<size_t> Backup::getAutoRemoveOrder() const {
    return m_autoRemoveOrder;
}
void Backup::preserve() {
    if (asp::fs::removeFile(m_path / "auto-remove.txt")) {
        m_autoRemoveOrder = std::nullopt;
    }
}

arc::Future<BackupInfo> Backup::loadInfo() {
    auto info = BackupInfo();

    auto ccgmData = (co_await async::runtime().spawnBlocking<Result<std::string>>([path = m_path] {
        return cc::parseCompressedCCFile(path / "CCGameManager.dat");
    })).unwrapOrDefault();

    pugi::xml_document ccgm;
    if (ccgm.load_buffer(ccgmData.data(), ccgmData.size())) {
        if (auto find = ccgm.select_single_node(
            "//k[normalize-space()=\"GS_value\"]/following-sibling::d/k[normalize-space()=\"6\"]/following-sibling::s"
        )) {
            info.starCount = find.node().text().as_int();
        }
        if (auto find = ccgm.select_single_node(
            "//k[normalize-space()=\"playerFrame\"]/following-sibling::i"
        )) {
            info.playerIcon = find.node().text().as_int();
        }
        if (auto find = ccgm.select_single_node(
            "//k[normalize-space()=\"playerColor\"]/following-sibling::i"
        )) {
            info.playerColor1 = find.node().text().as_int();
        }
        if (auto find = ccgm.select_single_node(
            "//k[normalize-space()=\"playerColor2\"]/following-sibling::i"
        )) {
            info.playerColor2 = find.node().text().as_int();
        }
        if (ccgm.select_single_node(
            "//k[normalize-space()=\"playerGlow\"]/following-sibling::t"
        )) {
            info.playerGlow = true;
        }
    }

    auto ccllData = (co_await async::runtime().spawnBlocking<Result<std::string>>([path = m_path] {
        return cc::parseCompressedCCFile(path / "CCLocalLevels.dat");
    })).unwrapOrDefault();

    pugi::xml_document ccll;
    if (ccll.load_buffer(ccllData.data(), ccllData.size())) {
        for (auto node : ccll
            .select_nodes("//k[normalize-space()=\"LLM_01\"]/following-sibling::d/d/k[normalize-space()=\"k2\"]/following-sibling::s[position()=1]")
        ) {
            info.levels.push_back(node.node().text().as_string());
        }
    }

    co_return info;
}

Result<> Backup::restoreBackup() const {
    auto saveDir = getGameSaveDir();
    for (auto name : { "CCGameManager.dat", "CCLocalLevels.dat" }) {
        auto src = m_path / name;
        if (!src.exists()) continue;
        if (auto res = asp::fs::copy(src, saveDir / name); !res) {
            return Err("Unable to restore backup: {}", res.unwrapErr());
        }
    }
    return Ok();
}
Result<> Backup::deleteBackup() const {
    if (auto res = asp::fs::removeDirAll(m_path, false); !res) {
        return Err("Unable to delete backup: {}", res.unwrapErr());
    }
    return Ok();
}

Backups::Backups() {
    // Android doesn't have the setting
    // I think the if statement below should work too but this is just to make
    // 100% absolutely sure
#ifdef GEODE_IS_MOBILE
    m_dir = dirs::getSaveDir() / "geode-backups";
#else
    m_dir = Mod::get()->template getSettingValue<asp::fs::Path>("backup-directory");
    if (m_dir.empty()) {
        m_dir = dirs::getSaveDir() / "geode-backups";
    }
#endif
}

Backups* Backups::get() {
    static auto inst = new Backups();
    return inst;
}

asp::fs::Path Backups::getDirectory() const {
    return m_dir;
}

Result<> Backups::createBackup(bool autoRemove) {
    auto time = Clock::now();
    auto dir = findFreeDirName(m_dir, formatDirName(time));
    if (auto res = file::createDirectoryAll(dir); !res) {
        return Err("Unable to create backup directory: {}", res.unwrapErr());
    }

    // Copy CC files
    auto saveDir = getGameSaveDir();
    for (auto name : { "CCGameManager.dat", "CCLocalLevels.dat" }) {
        auto src = saveDir / name;
        if (!src.exists()) continue;
        if (auto res = asp::fs::copy(src, dir / name); !res) {
            return Err("Unable to create backup: {}", res.unwrapErr());
        }
    }

    // Save metadata
    if (auto res = file::writeToJson(dir / "metadata.json", BackupMetadata(time)); !res) {
        return Err("Unable to save backup metadata: {}", res.unwrapErr());
    }

    if (autoRemove) {
        // Not a big deal if this fails
        (void)file::writeString(dir / "auto-remove.txt", fmt::format(
            "This backup will be removed when your set auto backup limit of {} is reached.\n\nIf you'd like to preserve this backup, delete this text file.",
            Mod::get()->getSettingValue<int64_t>("auto-backup-cleanup-limit")
        ));
    }

    if (m_backupsCache) {
        m_backupsCache->insert(m_backupsCache->begin(), Ref(new Backup(dir)));
    }

    return Ok();
}
std::pair<size_t, size_t> Backups::migrateAllFrom(asp::fs::Path const& path) {
    if (Backup::isBackup(path)) {
        if (Backup::migrate(m_dir, path)) {
            return std::make_pair(1, 0);
        }
        else {
            return std::make_pair(0, 1);
        }
    }

    size_t imported = 0;
    size_t failed = 0;
    for (auto const& folder : file::readDirectory(path).unwrapOrDefault()) {
        if (folder.isDir()) {
            auto [i, f] = this->migrateAllFrom(folder);
            imported += i;
            failed += f;
        }
    }
    return std::make_pair(imported, failed);
}
Result<> Backups::updateBackupsDirectory(asp::fs::Path const& dir) {
    if (m_dir.string() != dir.string()) {
        auto oldDir = m_dir;
        m_dir = dir;
        this->migrateAllFrom(oldDir);
        this->invalidateCache();
    }
    return Ok();
}
Result<> Backups::cleanupAutomated() {
    this->getAllBackups();
    int64_t limit = Mod::get()->getSettingValue<int64_t>("auto-backup-cleanup-limit");
    for (auto backup : *m_backupsCache) {
        auto order = backup->getAutoRemoveOrder();
        if (order && static_cast<int64_t>(*order) >= limit) {
            GEODE_UNWRAP(backup->deleteBackup());
        }
    }
    this->invalidateCache();
    return Ok();
}
std::vector<Ref<Backup>> Backups::getAllBackups(bool invalidateCache) {
    if (invalidateCache) {
        m_backupsCache = std::nullopt;
    }

    // Load backups from disk if no cache
    if (!m_backupsCache) {
        m_backupsCache.emplace(std::vector<Ref<Backup>>());
        for (auto const& b : file::readDirectory(m_dir, false).unwrapOrDefault()) {
            if (Backup::isBackup(b)) {
                m_backupsCache->push_back(Ref(new Backup(b)));
            }
        }
        std::sort(m_backupsCache->begin(), m_backupsCache->end(), [](auto const& first, auto const& second) {
            return first->m_meta.time > second->m_meta.time;
        });

        // Set auto-remove order after sorting by time
        size_t autoRemoveOrder = 0;
        for (auto& b : *m_backupsCache) {
            if (b->m_autoRemoveOrder) {
                b->m_autoRemoveOrder = autoRemoveOrder;
                autoRemoveOrder += 1;
            }
        }
    }

    // This is always true if we are here
    return *m_backupsCache;
}
void Backups::invalidateCache() {
    m_backupsCache = std::nullopt;
}
void Backups::fixNestedBackups(asp::fs::Path const& current) {
    for (auto const& folder : file::readDirectory(current).unwrapOrDefault()) {
        if (Backup::isBackup(folder)) {
            this->fixNestedBackups(folder);
            if (m_dir.string() != current.string()) {
                auto res = Backup::migrate(m_dir, folder);
                if (res) {
                    log::info("Fixed nested backup {}", folder);
                }
                else {
                    log::error("Unable to fix nested backup {}: {}", folder, res.unwrapErr());
                }
            }
        }
    }
}
void Backups::fixNestedBackups() {
    log::info("Fixing nested backups...");
    this->fixNestedBackups(m_dir);
}
