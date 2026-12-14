#pragma once

#include <QString>
#include <QStringList>
#include <optional>

class QJsonArray;
class QJsonObject;
class QSettings;
class QUrl;

namespace deck_codex {
enum class SessionMode { Chat, Artwork };

QString executable(const QSettings& settings);
QString executable(const QSettings& settings, const QStringList& applicationDirectories);
bool hasExplicitExecutable(const QSettings& settings);
bool setExecutable(QSettings& settings, const QUrl& file);
bool safeIdentifier(const QString& value, int limit);
QStringList
serverArguments(const QString& profile, const QStringList& disabledServers, SessionMode mode);
bool isolatedConfiguration(const QJsonObject& config, const QString& profile, SessionMode mode);
std::optional<QStringList> enabledServers(const QJsonObject& config);
bool isolatedThread(const QJsonObject& result, const QString& cwd, const QString& profile);
QStringList instructionSandboxArguments(const QJsonArray& sources, const QString& cwd);
} // namespace deck_codex
