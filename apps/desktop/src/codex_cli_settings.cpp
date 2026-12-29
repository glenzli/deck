#include "codex_cli_settings.hpp"

#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSettings>
#include <QStandardPaths>
#include <QUrl>
#include <algorithm>

namespace {
constexpr auto executableKey = "integrations/codexExecutable";

bool executableFile(const QString& path) {
    const QFileInfo file(path);
    return file.isFile() && file.isExecutable();
}

const QStringList disabledFeatures = {
    "apply_patch_freeform",
    "apps",
    "browser_use",
    "code_mode",
    "computer_use",
    "default_mode_request_user_input",
    "goals",
    "hooks",
    "in_app_browser",
    "in_app_local_automation",
    "memories",
    "mentions_v2",
    "multi_agent",
    "multi_agent_v2",
    "plugins",
    "remote_control",
    "remote_plugin",
    "search_tool",
    "shell_snapshot",
    "shell_tool",
    "skill_mcp_dependency_install",
    "skill_search",
    "tool_search",
    "undo",
    "unified_exec",
    "view_image"
};

bool disabled(const QJsonValue& value) {
    return value.isBool() && !value.toBool();
}

} // namespace

QString deck_codex::executable(const QSettings& settings) {
#ifdef Q_OS_MACOS
    return executable(
        settings,
        {QStringLiteral("/Applications"), QDir::home().filePath("Applications")}
    );
#else
    return executable(settings, {});
#endif
}

QString
deck_codex::executable(const QSettings& settings, const QStringList& applicationDirectories) {
    const auto selected = settings.value(executableKey).toString();
    if (!selected.isEmpty())
        return executableFile(selected) ? QFileInfo(selected).absoluteFilePath() : QString{};

    const auto desktopRuntime = qEnvironmentVariable("CODEX_APP_RUNTIME_CLI_PATH");
    if (QDir::isAbsolutePath(desktopRuntime) && executableFile(desktopRuntime))
        return desktopRuntime;

    // Finder launches may lack the runtime environment and the user's terminal PATH.
    // Try the embedded runtime layout across application directories before older bundles.
    for (const auto& bundlePath :
         {QStringLiteral(
              "ChatGPT.app/Contents/Resources/codex-cli/CodexCLI.app/Contents/MacOS/codex"
          ),
          QStringLiteral(
              "Codex.app/Contents/Resources/codex-cli/CodexCLI.app/Contents/MacOS/codex"
          ),
          QStringLiteral("Codex.app/Contents/Resources/codex"),
          QStringLiteral("ChatGPT.app/Contents/Resources/codex")}) {
        for (const auto& directory : applicationDirectories) {
            const auto candidate = QDir(directory).absoluteFilePath(bundlePath);
            if (executableFile(candidate))
                return candidate;
        }
    }

    const auto path = QStandardPaths::findExecutable(QStringLiteral("codex"));
    if (!path.isEmpty())
        return path;
    for (const auto& fallback :
         {QDir::home().filePath(".local/bin/codex"),
          QString("/opt/homebrew/bin/codex"),
          QString("/usr/local/bin/codex")})
        if (executableFile(fallback))
            return fallback;
    return {};
}

bool deck_codex::hasExplicitExecutable(const QSettings& settings) {
    return !settings.value(executableKey).toString().isEmpty();
}

bool deck_codex::setExecutable(QSettings& settings, const QUrl& file) {
    if (file.isEmpty())
        settings.remove(executableKey);
    else if (file.isLocalFile() && executableFile(file.toLocalFile()))
        settings.setValue(executableKey, file.toLocalFile());
    else
        return false;
    settings.sync();
    return true;
}

bool deck_codex::safeIdentifier(const QString& value, int limit) {
    return !value.trimmed().isEmpty() && value.size() <= limit
           && std::none_of(value.cbegin(), value.cend(), [](QChar character) {
                  return character.category() == QChar::Other_Control;
              });
}

QStringList deck_codex::serverArguments(
    const QString& profile,
    const QStringList& disabledServers,
    SessionMode mode
) {
    QStringList args{
        "app-server",
        "--listen",
        "stdio://",
        "-c",
        "approval_policy=\"never\"",
        "-c",
        "sandbox_mode=\"read-only\"",
        "-c",
        mode == SessionMode::Chat ? "web_search=\"live\"" : "web_search=\"disabled\"",
        "-c",
        "notify=[]",
        "-c",
        "project_doc_max_bytes=0",
        "-c",
        "analytics.enabled=false",
        "-c",
        "plugins._default.enabled=false",
        "-c",
        "features.skip_host_skill_discovery=true",
        "-c",
        QStringLiteral(
            "permissions={%1={filesystem={\":minimal\"=\"read\"},"
            "network={enabled=false}}}"
        )
            .arg(profile)
    };
    for (const auto& feature : disabledFeatures)
        args << "-c" << ("features." + feature + "=false");
    args << "-c"
         << (mode == SessionMode::Artwork ? "features.image_generation=true"
                                          : "features.image_generation=false");
    QStringList servers;
    for (const auto& name : disabledServers) {
        // Quote the literal TOML table key, including dots in a user's server name.
        const auto quoted = QJsonDocument(QJsonArray{name}).toJson(QJsonDocument::Compact);
        servers.append(QStringLiteral("%1={enabled=false}")
                           .arg(QString::fromUtf8(quoted.mid(1, quoted.size() - 2))));
    }
    if (!servers.isEmpty())
        args << "-c" << QStringLiteral("mcp_servers={%1}").arg(servers.join(","));
    qsizetype bytes = 0;
    for (const auto& arg : args)
        bytes += arg.toUtf8().size() + 1;
    return bytes <= 16 * 1024 ? args : QStringList{};
}

bool deck_codex::isolatedConfiguration(
    const QJsonObject& config,
    const QString& profile,
    SessionMode mode
) {
    const auto features = config.value("features").toObject();
    const auto plugins = config.value("plugins").toObject();
    const auto permissions = config.value("permissions").toObject().value(profile).toObject();
    const auto filesystem = permissions.value("filesystem").toObject();
    const auto network = permissions.value("network").toObject();
    const auto extends = permissions.value("extends");
    const auto imageGeneration = features.value("image_generation");
    const auto webSearch = config.value("web_search").toString();
    const bool knownWebSearch = webSearch == "disabled" || (mode == SessionMode::Chat
        && (webSearch == "live" || webSearch == "indexed" || webSearch == "cached"));
    if (config.value("approval_policy").toString() != "never"
        || config.value("sandbox_mode").toString() != "read-only"
        || !knownWebSearch
        || config.value("project_doc_max_bytes").toInt(-1) != 0
        || !disabled(plugins.value("_default").toObject().value("enabled"))
        || !disabled(network.value("enabled")) || (!extends.isUndefined() && !extends.isNull())
        || filesystem.value(":minimal").toString() != "read"
        || !features.value("skip_host_skill_discovery").toBool() || !imageGeneration.isBool()
        || imageGeneration.toBool() != (mode == SessionMode::Artwork))
        return false;
    for (auto entry = filesystem.begin(); entry != filesystem.end(); ++entry)
        if (entry.key() != ":minimal"
            && !(entry.key() == "glob_scan_max_depth" && entry.value().isNull()))
            return false;
    return std::all_of(
        disabledFeatures.cbegin(),
        disabledFeatures.cend(),
        [&](const auto& feature) { return disabled(features.value(feature)); }
    );
}

std::optional<QStringList> deck_codex::enabledServers(const QJsonObject& config) {
    const auto servers = config.value("mcp_servers");
    if (!servers.isUndefined() && !servers.isNull() && !servers.isObject())
        return std::nullopt;
    QStringList active;
    const auto configured = servers.toObject();
    for (auto entry = configured.constBegin(); entry != configured.constEnd(); ++entry)
        if (!disabled(entry.value().toObject().value("enabled")))
            active.append(entry.key());
    if (active.size() > 128 || std::any_of(active.cbegin(), active.cend(), [](const QString& name) {
            return !safeIdentifier(name, 120) || name.toUtf8().size() > 160;
        }))
        return std::nullopt;
    return active;
}

bool deck_codex::isolatedThread(
    const QJsonObject& result,
    const QString& cwd,
    const QString& profile
) {
    const auto sandbox = result.value("sandbox").toObject();
    const auto directory = QDir::fromNativeSeparators(result.value("cwd").toString());
    return directory == cwd && result.value("approvalPolicy").toString() == "never"
           && result.value("activePermissionProfile").toObject().value("id").toString() == profile
           && sandbox.value("type").toString() == "readOnly"
           && disabled(sandbox.value("networkAccess"))
           && result.value("thread").toObject().value("ephemeral").toBool();
}

// App Server loads the CLI's personal AGENTS files independently of project_doc_max_bytes.
// Limit only these two optional files in the child process, then verify the new thread again.
QStringList deck_codex::instructionSandboxArguments(const QJsonArray& sources, const QString& cwd) {
#ifdef Q_OS_MACOS
    const auto configuredHome = qEnvironmentVariable("CODEX_HOME");
    const QDir home(
        configuredHome.isEmpty() ? QDir::home().absoluteFilePath(".codex")
                                 : QDir(cwd).absoluteFilePath(configuredHome)
    );
    const auto canonicalHome = home.canonicalPath();
    if (canonicalHome.isEmpty())
        return {};
    QStringList paths;
    for (const auto* filename : {"AGENTS.md", "AGENTS.override.md"}) {
        const QFileInfo file(home.absoluteFilePath(filename));
        paths << file.absoluteFilePath() << QDir(canonicalHome).filePath(filename);
        const auto canonicalFile = file.canonicalFilePath();
        if (!canonicalFile.isEmpty())
            paths << canonicalFile;
    }
    paths.removeDuplicates();
    for (const auto& source : sources)
        if (!source.isString() || !paths.contains(source.toString()))
            return {};

    QStringList args;
    QString rules = "(version 1)(allow default)(deny file-read*";
    for (qsizetype index = 0; index < paths.size(); ++index) {
        const auto name = QStringLiteral("DECK_INSTRUCTION_%1").arg(index);
        args << "-D" << (name + "=" + paths[index]);
        rules += QStringLiteral(" (literal (param \"%1\"))").arg(name);
    }
    args << "-p" << (rules + ')');
    return args;
#else
    Q_UNUSED(sources);
    Q_UNUSED(cwd);
    return {};
#endif
}
