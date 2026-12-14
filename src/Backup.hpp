#pragma once

#include <Geode/DefaultInclude.hpp>
#include <Geode/binding/GameManager.hpp>
#include <Geode/utils/cocos.hpp>
#include <Geode/utils/async.hpp>
#include <matjson.hpp>
#include <asp/fs.hpp>
#include <chrono>
#include <optional>
#include <vector>

using namespace geode::prelude;

class Backups;

using Clock = std::chrono::system_clock;
using Time = std::chrono::time_point<Clock>;

struct BackupMetadata final {
	std::optional<std::string> name;
	std::string user = GameManager::get()->m_playerName;
	Time time = Clock::now();

	inline BackupMetadata() = default;
	inline BackupMetadata(Time time) : time(time) {}
};

template <>
struct matjson::Serialize<BackupMetadata> {
    static matjson::Value toJson(BackupMetadata const& info);
    static Result<BackupMetadata> fromJson(matjson::Value const& value);
};

struct BackupInfo final {
	int playerIcon = 0;
	int playerColor1 = 0;
	int playerColor2 = 0;
	std::optional<int> playerGlow = 0;
	int starCount = 0;
	std::vector<std::string> levels;
};

class Backup final : public CCObject {
private:
	asp::fs::Path m_path;
	BackupMetadata m_meta;
	std::optional<size_t> m_autoRemoveOrder;

	Backup(asp::fs::Path const& path);

	friend class Backups;

public:
	static Result<> migrate(asp::fs::Path const& backupsDir, asp::fs::Path const& existingDir);

    static bool isBackup(asp::fs::Path const& dir);

	asp::fs::Path getPath() const;
	Time getTime() const;
	std::string getUser() const;
	std::chrono::hours getTimeSince() const;
	bool hasLocalLevels() const;
	bool hasGameManager() const;

	bool isAutoRemove() const;
	std::optional<size_t> getAutoRemoveOrder() const;
	void preserve();

	arc::Future<BackupInfo> loadInfo();

	Result<> restoreBackup() const;
	Result<> deleteBackup() const;
};

class Backups final {
private:
	asp::fs::Path m_dir;
	std::optional<std::vector<Ref<Backup>>> m_backupsCache;

	Backups();
    void fixNestedBackups(asp::fs::Path const& current);

public:
	static Backups* get();

	asp::fs::Path getDirectory() const;
	std::pair<size_t, size_t> migrateAllFrom(asp::fs::Path const& path);
	Result<> createBackup(bool autoRemove);
	Result<> updateBackupsDirectory(asp::fs::Path const& dir);
	Result<> cleanupAutomated();
	std::vector<Ref<Backup>> getAllBackups(bool invalidateCache = false);
	void invalidateCache();
    void fixNestedBackups();
};
