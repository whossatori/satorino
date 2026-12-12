#include "providers/potat/PotatCommands.hpp"

#include "Application.hpp"
#include "common/network/NetworkRequest.hpp"
#include "common/network/NetworkResult.hpp"
#include "common/QLogging.hpp"
#include "singletons/Paths.hpp"
#include "singletons/Settings.hpp"
#include "util/QStringHash.hpp"  // IWYU pragma: keep

#include <QCryptographicHash>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QTimer>

#include <algorithm>
#include <array>
#include <limits>
#include <unordered_set>
#include <utility>

namespace chatterino {

namespace {

constexpr auto CATALOG_URL = "https://api.potat.app/help";
constexpr auto USERS_URL = "https://api.potat.app/users/";
constexpr int MAX_ATTEMPTS = 3;

QDateTime nextRetry(int attempts)
{
    constexpr auto delays = std::array{30, 120, 600};
    const auto seconds =
        delays.at(std::min(attempts - 1, int(delays.size()) - 1));
    return QDateTime::currentDateTimeUtc().addSecs(seconds);
}
constexpr auto CACHE_FILE = "potat-command-catalog.json";
constexpr auto META_FILE = "potat-command-catalog.meta.json";
constexpr qsizetype MAX_PAYLOAD_SIZE = 2 * 1024 * 1024;
constexpr qsizetype MAX_CHANNEL_PAYLOAD_SIZE = 1024 * 1024;
constexpr qsizetype MAX_BATCH_PAYLOAD_SIZE =
    potat::detail::MAX_USERS_PER_REQUEST * MAX_CHANNEL_PAYLOAD_SIZE;
constexpr qsizetype MAX_METADATA_SIZE = 4096;
constexpr qsizetype MAX_CHANNEL_COMMANDS = 200;
constexpr qsizetype MAX_PREFIXES = 8;
constexpr qsizetype MAX_HELP_LENGTH = 512;
constexpr qsizetype MAX_COMMANDS = 1000;
constexpr qsizetype MAX_ALIASES = 3000;
constexpr qsizetype MAX_USAGE_LENGTH = 2048;

QString cachePath()
{
    return getApp()->getPaths().cacheFilePath(QString::fromLatin1(CACHE_FILE));
}

QString metadataPath()
{
    return getApp()->getPaths().cacheFilePath(QString::fromLatin1(META_FILE));
}

bool validCommandName(const QString &name)
{
    static const QRegularExpression expression(
        QStringLiteral("^[a-zA-Z0-9_-]{1,64}$"));
    return expression.match(name).hasMatch();
}

bool hasLeadingCommand(const QString &form, const QString &command)
{
    const auto bounded = form.trimmed().left(MAX_USAGE_LENGTH);
    if (!bounded.startsWith(QChar('#')))
    {
        return false;
    }
    qsizetype end = 1;
    while (end < bounded.size() && !bounded.at(end).isSpace())
    {
        ++end;
    }
    const auto names = bounded.mid(1, end - 1).split(QChar('/'));
    return std::ranges::all_of(names, validCommandName) &&
           names.contains(command, Qt::CaseInsensitive);
}

QString removeLeadingCommand(QString form, const QString &command)
{
    form = form.trimmed();
    if (hasLeadingCommand(form, command))
    {
        qsizetype end = 0;
        while (end < form.size() && !form.at(end).isSpace())
        {
            ++end;
        }
        form = form.mid(end).trimmed();
    }
    return form;
}

completion::CommandUsage normalizeUsage(const QString &raw,
                                        const QString &command)
{
    auto usage = raw.trimmed().left(MAX_USAGE_LENGTH);
    usage.replace(QRegularExpression(QStringLiteral("[\\r\\n]+")),
                  QStringLiteral(" | "));
    auto forms = completion::splitCommandUsageForms(usage);
    bool alternatives = false;
    for (qsizetype i = 1; i < forms.size(); ++i)
    {
        alternatives |= hasLeadingCommand(forms.at(i), command);
    }
    bool hasOtherCommand = false;
    for (auto &form : forms)
    {
        form = removeLeadingCommand(std::move(form), command);
        for (const auto &field : completion::splitCommandUsageFields(form))
        {
            hasOtherCommand |= field.startsWith(QChar('#'));
        }
        if (form.isEmpty() && forms.size() > 1)
        {
            form = QStringLiteral("no arguments");
        }
    }
    return completion::compileCommandUsage(forms.join(QStringLiteral(" | ")),
                                           alternatives, hasOtherCommand);
}

QString flagValueHint(const QJsonObject &flag)
{
    const auto name = flag.value(QStringLiteral("name")).toString();
    for (const auto &field :
         completion::splitCommandUsageFields(flag.value(QStringLiteral("usage"))
                                                 .toString()
                                                 .left(MAX_USAGE_LENGTH)))
    {
        const auto prefix = name + QChar(':');
        if (field.startsWith(prefix, Qt::CaseInsensitive))
        {
            const auto value = field.mid(prefix.size());
            if (value.contains(QChar('<')))
            {
                return value;
            }
        }
    }
    const auto type = flag.value(QStringLiteral("type")).toString();
    if (type == QStringLiteral("boolean"))
    {
        return QStringLiteral("<true|false>");
    }
    if (type.contains(QStringLiteral("int")))
    {
        return QStringLiteral("<number>");
    }
    return QStringLiteral("<%1>").arg(name);
}

std::vector<completion::CommandUsageOption> commandOptions(
    const QJsonObject &object, const QString &command)
{
    std::vector<completion::CommandUsageOption> options;
    qsizetype count = 0;
    for (const auto &value : object.value(QStringLiteral("flags")).toArray())
    {
        if (++count > 32)
        {
            break;
        }
        const auto flag = value.toObject();
        const auto name =
            flag.value(QStringLiteral("name")).toString().toLower();
        if (!validCommandName(name) ||
            !hasLeadingCommand(flag.value(QStringLiteral("usage")).toString(),
                               command))
        {
            continue;
        }
        completion::CommandUsageOption option{
            .name = name,
            .valueHint = flagValueHint(flag),
        };
        for (const auto &aliasValue :
             flag.value(QStringLiteral("aliases")).toArray())
        {
            const auto alias = aliasValue.toString().toLower();
            if (option.aliases.size() < 16 && validCommandName(alias))
            {
                option.aliases.push_back(alias);
            }
        }
        options.push_back(std::move(option));
    }
    return options;
}

std::shared_ptr<const completion::CommandUsage> documentedAliasUsage(
    const QJsonObject &object, const QString &alias)
{
    const auto raw = object.value(QStringLiteral("usage")).toString();
    if (hasLeadingCommand(raw, alias))
    {
        auto usage = normalizeUsage(raw, alias);
        usage.options = commandOptions(object, alias);
        return std::make_shared<const completion::CommandUsage>(
            std::move(usage));
    }

    qsizetype count = 0;
    for (const auto &value : object.value(QStringLiteral("examples")).toArray())
    {
        if (++count > 32)
        {
            break;
        }
        const auto input = value.toObject()
                               .value(QStringLiteral("input"))
                               .toString()
                               .left(MAX_USAGE_LENGTH);
        if (!hasLeadingCommand(input, alias))
        {
            continue;
        }
        for (const auto &field : completion::splitCommandUsageFields(
                 removeLeadingCommand(input, alias)))
        {
            if (!field.contains(QChar(':')) && !field.startsWith(QChar('-')))
            {
                return {};
            }
        }
    }
    completion::CommandUsage best;
    count = 0;
    for (const auto &value : object.value(QStringLiteral("flags")).toArray())
    {
        if (++count > 32)
        {
            break;
        }
        const auto rawForm = value.toObject()
                                 .value(QStringLiteral("usage"))
                                 .toString()
                                 .left(MAX_USAGE_LENGTH);
        if (!hasLeadingCommand(rawForm, alias))
        {
            continue;
        }
        auto form = normalizeUsage(rawForm, alias);
        if (form.kind != completion::CommandUsage::Kind::Named ||
            form.fields.size() <= best.fields.size())
        {
            continue;
        }

        for (auto &field : form.fields)
        {
            const auto colon = field.indexOf(QChar(':'));
            const auto name = field.left(colon);
            const auto valueHint = field.mid(colon + 1);
            if (!valueHint.contains(QChar('<')))
            {
                field = name + QStringLiteral(":<%1>").arg(name);
            }
        }
        form.text = form.fields.join(QChar(' '));
        best = std::move(form);
    }
    if (best.fields.isEmpty())
    {
        return {};
    }
    best.options = commandOptions(object, alias);
    return std::make_shared<const completion::CommandUsage>(std::move(best));
}

bool validLogin(const QString &login)
{
    static const QRegularExpression expression(
        QStringLiteral("^[a-z0-9_]{1,25}$"));
    return expression.match(login).hasMatch();
}

bool validInvocation(const QString &text)
{
    if (text.isEmpty() || text.size() > 64 || text.contains(QChar(' ')))
    {
        return false;
    }
    static const QRegularExpression meta(
        QStringLiteral(R"([.\\+*?\[\](){}|^$])"));
    return !meta.match(text).hasMatch();
}

bool usablePrefix(const QString &prefix)
{
    if (!validInvocation(prefix) || prefix.size() > 16)
    {
        return false;
    }
    return prefix != QStringLiteral("/") && prefix != QStringLiteral(".") &&
           prefix != QStringLiteral("@") && prefix != QStringLiteral("$") &&
           !prefix.startsWith(QStringLiteral("$$"));
}

QString literalInvocation(QString trigger)
{
    trigger = trigger.trimmed();
    if (trigger.size() >= 2 && trigger.startsWith(QChar('/')) &&
        trigger.endsWith(QChar('/')))
    {
        trigger = trigger.mid(1, trigger.size() - 2);
    }
    if (!trigger.startsWith(QChar('^')))
    {
        return {};
    }
    trigger = trigger.mid(1);
    if (trigger.endsWith(QChar('$')))
    {
        trigger.chop(1);
    }
    if (!validInvocation(trigger))
    {
        return {};
    }
    return trigger;
}

QString cleanHelp(const QString &raw)
{
    auto text = raw.trimmed().left(MAX_HELP_LENGTH);
    text.replace(QRegularExpression(QStringLiteral("[\\r\\n]+")),
                 QStringLiteral(" "));
    return text.simplified();
}

bool commandExpired(const QJsonObject &object)
{
    const auto expires =
        object.value(QStringLiteral("expires_at")).toString().trimmed();
    if (expires.isEmpty())
    {
        return false;
    }
    const auto when = QDateTime::fromString(expires, Qt::ISODate);
    return when.isValid() && when < QDateTime::currentDateTimeUtc();
}

bool userRestricted(const QJsonObject &object)
{
    const auto ids = object.value(QStringLiteral("user_trigger_ids"));
    return ids.isArray() && !ids.toArray().isEmpty();
}

QString longestPrefix(const QStringList &prefixes, const QString &invocation)
{
    QString matched;
    for (const auto &prefix : prefixes)
    {
        if (prefix.size() > matched.size() &&
            invocation.startsWith(prefix, Qt::CaseInsensitive))
        {
            matched = prefix;
        }
    }
    return matched;
}

void addChannelCommand(PotatChannelRecord &record, const QString &invocation,
                       const QString &help)
{
    if (record.commands.size() >= MAX_CHANNEL_COMMANDS ||
        !validInvocation(invocation))
    {
        return;
    }
    const auto matched = longestPrefix(record.prefixes, invocation);
    PotatChannelCommand command;
    if (!matched.isEmpty() && invocation.size() > matched.size())
    {
        command.prefix = matched;
        command.name = invocation.mid(matched.size());
    }
    else if (matched.isEmpty())
    {
        command.prefix = invocation;
    }
    else
    {
        return;
    }
    const auto key = (command.prefix + command.name).toLower();
    const auto duplicate = std::ranges::any_of(
        record.commands, [&](const PotatChannelCommand &existing) {
            return (existing.prefix + existing.name)
                       .compare(key, Qt::CaseInsensitive) == 0;
        });
    if (duplicate)
    {
        return;
    }
    command.usage = help;
    record.commands.push_back(std::move(command));
}

QStringList readPrefixes(const QJsonValue &value)
{
    QStringList prefixes;
    const auto append = [&](const QString &raw) {
        const auto prefix = raw.trimmed();
        if (prefixes.size() >= MAX_PREFIXES || !usablePrefix(prefix))
        {
            return;
        }
        const auto exists =
            std::ranges::any_of(prefixes, [&](const QString &existing) {
                return existing.compare(prefix, Qt::CaseInsensitive) == 0;
            });
        if (!exists)
        {
            prefixes.push_back(prefix);
        }
    };
    if (value.isArray())
    {
        for (const auto &entry : value.toArray())
        {
            append(entry.toString());
        }
    }
    else if (value.isString())
    {
        append(value.toString());
    }
    if (prefixes.isEmpty())
    {
        prefixes.push_back(QStringLiteral("#"));
    }
    return prefixes;
}

void readCustomCommands(PotatChannelRecord &record, const QJsonArray &commands)
{
    for (const auto &value : commands)
    {
        if (record.commands.size() >= MAX_CHANNEL_COMMANDS)
        {
            break;
        }
        const auto object = value.toObject();
        if (object.isEmpty() ||
            !object.value(QStringLiteral("active")).toBool(false) ||
            commandExpired(object) || userRestricted(object))
        {
            continue;
        }
        const auto help =
            cleanHelp(object.value(QStringLiteral("help")).toString());
        const auto trigger = object.value(QStringLiteral("trigger")).toString();
        if (!trigger.trimmed().isEmpty())
        {
            const auto invocation = literalInvocation(trigger);
            if (!invocation.isEmpty())
            {
                addChannelCommand(record, invocation, help);
            }
            continue;
        }
        auto name = object.value(QStringLiteral("name")).toString().trimmed();
        if (name.startsWith(QStringLiteral("{any}")))
        {
            name = name.mid(QStringLiteral("{any}").size());
            if (!validInvocation(name))
            {
                continue;
            }
            for (const auto &prefix : record.prefixes)
            {
                addChannelCommand(record, prefix + name, help);
            }
            continue;
        }
        if (!name.isEmpty())
        {
            addChannelCommand(record, name, help);
        }
    }
}

}  // namespace

namespace potat::detail {

std::vector<PotatCommand> parseCommands(const QByteArray &payload)
{
    if (payload.isEmpty() || payload.size() > MAX_PAYLOAD_SIZE)
    {
        return {};
    }

    QJsonParseError error;
    const auto document = QJsonDocument::fromJson(payload, &error);
    if (error.error != QJsonParseError::NoError || !document.isArray())
    {
        return {};
    }

    std::vector<PotatCommand> commands;
    commands.reserve(
        std::min<qsizetype>(document.array().size(), MAX_COMMANDS) * 2);
    std::unordered_set<QString> names;
    qsizetype count = 0;
    qsizetype aliasCount = 0;
    for (const auto &value : document.array())
    {
        if (++count > MAX_COMMANDS)
        {
            break;
        }
        const auto object = value.toObject();
        if (object.isEmpty() ||
            object.value(QStringLiteral("isDisabled")).toBool(false))
        {
            continue;
        }

        const auto name =
            object.value(QStringLiteral("name")).toString().trimmed();
        if (!validCommandName(name) || !names.insert(name.toLower()).second)
        {
            continue;
        }
        auto usage = normalizeUsage(
            object.value(QStringLiteral("usage")).toString(), name);
        usage.options = commandOptions(object, name);
        for (auto &form : usage.forms)
        {
            form.options = usage.options;
        }
        const auto hint =
            std::make_shared<const completion::CommandUsage>(std::move(usage));
        commands.push_back({
            .name = name,
            .usage = hint->text,
            .dynamicUsage =
                hint->kind != completion::CommandUsage::Kind::Static &&
                hint->kind != completion::CommandUsage::Kind::Alternatives,
            .alias = false,
            .argumentHint = hint,
        });

        for (const auto &aliasValue :
             object.value(QStringLiteral("aliases")).toArray())
        {
            if (aliasCount >= MAX_ALIASES)
            {
                break;
            }
            const auto alias = aliasValue.toString().trimmed();
            if (!validCommandName(alias) ||
                !names.insert(alias.toLower()).second)
            {
                continue;
            }
            const auto aliasHint = documentedAliasUsage(object, alias);
            commands.push_back({
                .name = alias,
                .usage = aliasHint ? aliasHint->text
                                   : QStringLiteral("Alias for #%1").arg(name),
                .dynamicUsage =
                    aliasHint &&
                    aliasHint->kind != completion::CommandUsage::Kind::Static &&
                    aliasHint->kind !=
                        completion::CommandUsage::Kind::Alternatives,
                .alias = true,
                .argumentHint = aliasHint,
            });
            ++aliasCount;
        }
    }

    std::ranges::stable_sort(commands, [](const auto &left, const auto &right) {
        return left.name.compare(right.name, Qt::CaseInsensitive) < 0;
    });
    return commands;
}

static PotatChannelRecord channelRecord(const QJsonObject &channel)
{
    PotatChannelRecord record;
    // Prefer the explicit bot state used by the existing API integration.
    const auto state = channel.value(QStringLiteral("state"));
    record.joined = state.isString()
                        ? state.toString() == QStringLiteral("JOINED")
                        : channel.value(QStringLiteral("isChannel")).toBool();
    if (record.joined)
    {
        const auto settings =
            channel.value(QStringLiteral("settings")).toObject();
        auto prefix = settings.value(QStringLiteral("prefix"));
        if (prefix.isUndefined())
        {
            prefix = channel.value(QStringLiteral("prefix"));
        }
        record.prefixes = readPrefixes(prefix);
        readCustomCommands(record,
                           channel.value(QStringLiteral("commands")).toArray());
    }
    return record;
}

std::optional<PotatChannelRecord> parseChannel(const QByteArray &payload)
{
    if (payload.isEmpty() || payload.size() > MAX_CHANNEL_PAYLOAD_SIZE)
    {
        return std::nullopt;
    }
    const auto document = QJsonDocument::fromJson(payload);
    const auto data = document.object().value(QStringLiteral("data"));
    if (!data.isArray())
    {
        return std::nullopt;
    }

    const auto items = data.toArray();
    if (items.isEmpty())
    {
        return PotatChannelRecord{};
    }
    return channelRecord(
        items.first().toObject().value(QStringLiteral("channel")).toObject());
}

static bool validChannelFields(const QJsonObject &channel)
{
    const auto state = channel.value(QStringLiteral("state"));
    const auto isChannel = channel.value(QStringLiteral("isChannel"));
    const auto hasState = state.toString() == QStringLiteral("JOINED") ||
                          state.toString() == QStringLiteral("PARTED");
    if ((!isChannel.isUndefined() && !isChannel.isBool()) ||
        (!hasState && !(state.isUndefined() && isChannel.isBool())))
    {
        return false;
    }

    const auto prefix = channel.value(QStringLiteral("prefix"));
    const auto settings = channel.value(QStringLiteral("settings"));
    const auto commands = channel.value(QStringLiteral("commands"));
    if ((!prefix.isUndefined() && !prefix.isString()) ||
        (!settings.isUndefined() && !settings.isObject()) ||
        (!commands.isUndefined() && !commands.isArray()))
    {
        return false;
    }

    const auto legacyPrefix =
        settings.toObject().value(QStringLiteral("prefix"));
    if (!legacyPrefix.isArray())
    {
        return legacyPrefix.isUndefined() || legacyPrefix.isString();
    }
    const auto prefixes = legacyPrefix.toArray();
    return std::ranges::all_of(prefixes, [](const QJsonValue &value) {
        return value.isString();
    });
}

QHash<QString, ChannelResponseRecord> parseChannelResponse(
    const QByteArray &payload, const QStringList &logins)
{
    const bool single = logins.size() == 1;
    if (payload.isEmpty() ||
        payload.size() > (single ? MAX_CHANNEL_PAYLOAD_SIZE
                                 : MAX_BATCH_PAYLOAD_SIZE))
    {
        return {};
    }

    const auto envelope = QJsonDocument::fromJson(payload).object();
    const auto status = envelope.value(QStringLiteral("statusCode"));
    if (!status.isUndefined() && status.toInt() != 200)
    {
        return {};
    }
    const auto items = envelope.value(QStringLiteral("data")).toArray();
    const QSet<QString> requested(logins.begin(), logins.end());
    QSet<QString> seen;
    QHash<QString, ChannelResponseRecord> records;
    for (const auto &item : items)
    {
        const auto entry = item.toObject();
        const auto user = entry.value(QStringLiteral("user")).toObject();
        const auto login =
            user.value(QStringLiteral("username")).toString().toLower();
        const auto platform = user.value(QStringLiteral("platform"));
        if (!requested.contains(login) ||
            (!platform.isUndefined() &&
             platform.toString().compare(QStringLiteral("twitch"),
                                         Qt::CaseInsensitive) != 0))
        {
            continue;
        }
        if (seen.contains(login))
        {
            // An ambiguous login must not replace a cached channel.
            records.remove(login);
            continue;
        }
        seen.insert(login);

        const auto channel = entry.value(QStringLiteral("channel")).toObject();
        if (!validChannelFields(channel))
        {
            continue;
        }

        const bool original = single && items.size() == 1;
        auto recordPayload = original
                                 ? payload
                                 : QJsonDocument(QJsonObject{
                                       {QStringLiteral("data"), QJsonArray{entry}},
                                   }).toJson(QJsonDocument::Compact);
        if (recordPayload.size() <= MAX_CHANNEL_PAYLOAD_SIZE)
        {
            records.insert(login, {channelRecord(channel),
                                   std::move(recordPayload), original});
        }
    }
    return records;
}

QJsonObject channelMetadata(const QString &login, const QString &etag,
                            const QByteArray &payload)
{
    const auto digest =
        QCryptographicHash::hash(payload, QCryptographicHash::Sha256).toHex();
    return {{QStringLiteral("login"), login},
            {QStringLiteral("etag"), etag},
            {QStringLiteral("sha256"), QString::fromLatin1(digest)}};
}

QString channelValidator(const QJsonObject &metadata, const QString &login,
                         const QByteArray &payload)
{
    if (metadata.value(QStringLiteral("login")).toString() != login)
    {
        return {};
    }
    const auto digest =
        QCryptographicHash::hash(payload, QCryptographicHash::Sha256).toHex();
    if (metadata.value(QStringLiteral("sha256")).toString() !=
        QString::fromLatin1(digest))
    {
        return {};
    }
    return metadata.value(QStringLiteral("etag")).toString();
}

}  // namespace potat::detail

PotatCommands::PotatCommands()
{
    this->requestClock_.start();
    this->requestTimer_.setSingleShot(true);
    this->requestTimer_.setTimerType(Qt::PreciseTimer);
    QObject::connect(&this->requestTimer_, &QTimer::timeout, this,
                     &PotatCommands::pumpRequests);
}

void PotatCommands::pumpRequests()
{
    if (isAppAboutToQuit())
    {
        this->requestTimer_.stop();
        return;
    }
    const auto now = this->requestClock_.elapsed();
    const auto delay = this->requestQueue_.waitMs(now);
    if (!delay)
    {
        this->requestTimer_.stop();
        return;
    }
    if (*delay > 0)
    {
        // Recheck the monotonic deadline when a long server pause spans
        // multiple QTimer intervals.
        this->requestTimer_.start(
            int(std::min(*delay, qint64(std::numeric_limits<int>::max()))));
        return;
    }

    this->requestTimer_.stop();
    const auto lookups = this->requestQueue_.take(now);
    if (lookups.front().login.isEmpty())
    {
        this->requestCatalog(lookups.front().useEtag);
    }
    else
    {
        this->requestChannels(lookups);
    }
}

bool PotatCommands::pauseOnThrottle(const NetworkResult &result)
{
    if (!this->requestQueue_.throttle(
            result.status().value_or(0), result.retryAfter(),
            this->requestClock_.elapsed(), QDateTime::currentDateTimeUtc()))
    {
        return false;
    }

    qCWarning(chatterinoApp) << "[Potat] Pausing API requests after HTTP"
                             << result.status().value_or(0);
    return true;
}

void PotatCommands::ensureLoaded()
{
    if (!getSettings()->includePotatCommands)
    {
        return;
    }
    if (!this->cacheChecked_)
    {
        this->loadCache();
    }
    if (this->fetchedThisSession_ || this->requestInFlight_ ||
        this->requestAttempts_ >= MAX_ATTEMPTS ||
        this->requestQueue_.contains({}) ||
        (this->nextRetryAt_.isValid() &&
         QDateTime::currentDateTimeUtc() < this->nextRetryAt_))
    {
        return;
    }
    this->requestQueue_.enqueue({{}}, this->requestClock_.elapsed());
    this->pumpRequests();
}

const std::vector<PotatCommand> &PotatCommands::commands() const
{
    return this->commands_;
}

bool PotatCommands::isLoading() const
{
    return this->requestInFlight_ || this->requestQueue_.contains({});
}

void PotatCommands::loadCache()
{
    this->cacheChecked_ = true;

    QFile metadata(metadataPath());
    if (metadata.open(QIODevice::ReadOnly))
    {
        const auto object =
            QJsonDocument::fromJson(metadata.read(MAX_METADATA_SIZE + 1))
                .object();
        this->etag_ = object.value(QStringLiteral("etag")).toString();
    }

    QFile cache(cachePath());
    if (!cache.open(QIODevice::ReadOnly))
    {
        return;
    }
    auto commands =
        potat::detail::parseCommands(cache.read(MAX_PAYLOAD_SIZE + 1));
    if (!commands.empty())
    {
        this->commands_ = std::move(commands);
    }
}

void PotatCommands::requestCatalog(bool useEtag)
{
    this->requestInFlight_ = true;
    ++this->requestAttempts_;

    auto request = NetworkRequest(CATALOG_URL)
                       .header("Accept", "application/json")
                       .timeout(8000)
                       .caller(this);
    if (useEtag && !this->etag_.isEmpty())
    {
        request = std::move(request).header("If-None-Match", this->etag_);
    }
    const auto throttled = [this](const NetworkResult &result) {
        if (!this->pauseOnThrottle(result))
        {
            return false;
        }
        if (this->requestAttempts_ < MAX_ATTEMPTS)
        {
            this->requestQueue_.enqueue({{}}, this->requestClock_.elapsed());
        }
        return true;
    };
    std::move(request)
        .onSuccess([this, throttled](const NetworkResult &result) {
            if (throttled(result))
            {
                return;
            }
            this->requestQueue_.noteSuccess();
            if (result.status() == 304)
            {
                if (this->commands_.empty())
                {
                    this->etag_.clear();
                    this->retryWithoutEtag_ = true;
                    return;
                }
                this->fetchedThisSession_ = true;
                return;
            }

            auto commands = potat::detail::parseCommands(result.getData());
            if (commands.empty())
            {
                qCWarning(chatterinoApp)
                    << "[Potat] Ignoring an invalid command catalog.";
                this->nextRetryAt_ = nextRetry(this->requestAttempts_);
                return;
            }
            this->commands_ = std::move(commands);
            this->etag_ = QString::fromUtf8(result.etag());
            this->fetchedThisSession_ = true;
            if (this->saveCache(result.getData()))
            {
                this->saveMetadata();
            }
        })
        .onError([this, throttled](const NetworkResult &result) {
            if (throttled(result))
            {
                return;
            }
            this->nextRetryAt_ = nextRetry(this->requestAttempts_);
            qCWarning(chatterinoApp)
                << "[Potat] Command catalog request failed:"
                << result.formatError();
        })
        .finally([this] {
            this->requestInFlight_ = false;
            if (std::exchange(this->retryWithoutEtag_, false) &&
                this->requestAttempts_ < MAX_ATTEMPTS)
            {
                this->requestQueue_.enqueue({{}, false},
                                            this->requestClock_.elapsed());
            }
            this->requestQueue_.finish();
            this->commandsUpdated.invoke();
            this->pumpRequests();
        })
        .execute();
}

bool PotatCommands::saveCache(const QByteArray &payload) const
{
    QSaveFile file(cachePath());
    if (!file.open(QIODevice::WriteOnly) ||
        file.write(payload) != payload.size())
    {
        return false;
    }
    return file.commit();
}

QString PotatCommands::normalizeLogin(const QString &channelLogin)
{
    const auto login = channelLogin.trimmed().toLower();
    if (!validLogin(login))
    {
        return {};
    }
    return login;
}

PotatCommands::ChannelState *PotatCommands::channelState(
    const QString &channelLogin)
{
    const auto login = normalizeLogin(channelLogin);
    if (login.isEmpty())
    {
        return nullptr;
    }
    return &this->channelStates_[login];
}

const PotatCommands::ChannelState *PotatCommands::channelState(
    const QString &channelLogin) const
{
    const auto login = normalizeLogin(channelLogin);
    if (login.isEmpty())
    {
        return nullptr;
    }
    const auto it = this->channelStates_.constFind(login);
    if (it == this->channelStates_.cend())
    {
        return nullptr;
    }
    return &(*it);
}

void PotatCommands::ensureChannel(const QString &channelLogin)
{
    if (!getSettings()->includePotatCommands)
    {
        return;
    }
    auto *state = this->channelState(channelLogin);
    if (state == nullptr)
    {
        return;
    }
    const auto login = normalizeLogin(channelLogin);
    if (!state->cacheChecked)
    {
        this->loadChannelCache(login);
    }
    if (state->fetchedThisSession || state->requestInFlight ||
        state->requestAttempts >= MAX_ATTEMPTS ||
        this->requestQueue_.contains(login) ||
        (state->nextRetryAt.isValid() &&
         QDateTime::currentDateTimeUtc() < state->nextRetryAt))
    {
        return;
    }
    this->requestQueue_.enqueue({login, true, !state->retryIndividually},
                                this->requestClock_.elapsed());
    this->pumpRequests();
}

bool PotatCommands::channelReady(const QString &channelLogin) const
{
    const auto *state = this->channelState(channelLogin);
    return state != nullptr && state->ready;
}

bool PotatCommands::isChannelLoading(const QString &channelLogin) const
{
    const auto *state = this->channelState(channelLogin);
    return state != nullptr &&
           (state->requestInFlight ||
            this->requestQueue_.contains(normalizeLogin(channelLogin)));
}

bool PotatCommands::isJoined(const QString &channelLogin) const
{
    const auto *state = this->channelState(channelLogin);
    return state != nullptr && state->ready && state->record.joined;
}

bool PotatCommands::suggestionQuery(const QString &channelLogin,
                                    const QString &query) const
{
    if (query.isEmpty())
    {
        return false;
    }
    const auto *state = this->channelState(channelLogin);
    if (state == nullptr || !state->ready)
    {
        return query.startsWith(QChar('#'));
    }
    if (!state->record.joined)
    {
        return false;
    }
    for (const auto &prefix : state->record.prefixes)
    {
        if (query.startsWith(prefix, Qt::CaseInsensitive))
        {
            return true;
        }
    }
    const bool includeUnprefixed = getSettings()->showPotatUnprefixedCommands;
    for (const auto &command : state->record.commands)
    {
        if (!command.usesChannelPrefix() && !includeUnprefixed)
        {
            continue;
        }
        const auto invocation = command.prefix + command.name;
        if (!invocation.isEmpty() &&
            invocation.startsWith(query, Qt::CaseInsensitive))
        {
            return true;
        }
    }
    return false;
}

QStringList PotatCommands::prefixesFor(const QString &channelLogin) const
{
    const auto *state = this->channelState(channelLogin);
    if (state == nullptr || !state->ready || !state->record.joined)
    {
        return {};
    }
    return state->record.prefixes;
}

const std::vector<PotatChannelCommand> &PotatCommands::channelCommands(
    const QString &channelLogin) const
{
    static const std::vector<PotatChannelCommand> empty;
    const auto *state = this->channelState(channelLogin);
    if (state == nullptr || !state->ready || !state->record.joined)
    {
        return empty;
    }
    return state->record.commands;
}

void PotatCommands::loadChannelCache(const QString &login)
{
    auto *state = this->channelState(login);
    if (state == nullptr)
    {
        return;
    }
    state->cacheChecked = true;
    QFile cache(getApp()->getPaths().cacheFilePath(
        QStringLiteral("potat-channel-%1.json").arg(login)));
    if (!cache.open(QIODevice::ReadOnly))
    {
        return;
    }
    const auto payload = cache.read(MAX_CHANNEL_PAYLOAD_SIZE + 1);
    auto record = potat::detail::parseChannel(payload);
    if (!record)
    {
        return;
    }
    QFile metadata(getApp()->getPaths().cacheFilePath(
        QStringLiteral("potat-channel-%1.meta.json").arg(login)));
    if (metadata.open(QIODevice::ReadOnly))
    {
        const auto object =
            QJsonDocument::fromJson(metadata.read(MAX_METADATA_SIZE + 1))
                .object();
        state->etag = potat::detail::channelValidator(object, login, payload);
    }
    state->record = std::move(*record);
    state->ready = true;
}

void PotatCommands::requestChannels(
    const std::vector<potat::detail::Lookup> &lookups)
{
    QStringList logins;
    for (const auto &lookup : lookups)
    {
        auto *state = this->channelState(lookup.login);
        state->requestInFlight = true;
        ++state->requestAttempts;
        logins.append(lookup.login);
    }

    // Normalized logins are URL-safe and never contain the comma delimiter.
    auto request = NetworkRequest(QString::fromLatin1(USERS_URL) +
                                  logins.join(QChar(',')))
                       .sensitive()
                       .header("Accept", "application/json")
                       .timeout(8000)
                       .caller(this);
    const bool single = lookups.size() == 1;
    const auto *first = this->channelState(logins.front());
    // The API publishes no batch validator contract. A per-login tag can
    // validate only the original single-login response.
    const bool conditional = single && lookups.front().useEtag &&
                             first->ready && !first->etag.isEmpty();
    if (conditional)
    {
        request = std::move(request).header("If-None-Match", first->etag);
    }

    const auto handle = [this, lookups, logins, single,
                         conditional](const NetworkResult &result) {
        if (this->pauseOnThrottle(result))
        {
            const auto now = this->requestClock_.elapsed();
            for (const auto &lookup : lookups)
            {
                if (this->channelState(lookup.login)->requestAttempts <
                    MAX_ATTEMPTS)
                {
                    this->requestQueue_.enqueue(lookup, now);
                }
            }
            return;
        }

        const auto status = result.status();
        if (status == 304 && conditional &&
            this->channelState(logins.front())->ready)
        {
            this->requestQueue_.noteSuccess();
            this->channelState(logins.front())->fetchedThisSession = true;
            return;
        }
        if (status == 404)
        {
            this->requestQueue_.noteSuccess();
            if (single)
            {
                auto *state = this->channelState(logins.front());
                state->record = {};
                state->etag.clear();
                state->ready = true;
                state->fetchedThisSession = true;
                return;
            }
        }

        QHash<QString, potat::detail::ChannelResponseRecord> records;
        if (status == 200 && result.error() == QNetworkReply::NoError)
        {
            this->requestQueue_.noteSuccess();
            records = potat::detail::parseChannelResponse(result.getData(),
                                                          logins);
        }
        else if (status != 404)
        {
            qCWarning(chatterinoApp) << "[Potat] Channel record request failed:"
                                     << result.formatError();
        }

        for (const auto &login : logins)
        {
            auto *state = this->channelState(login);
            auto validated = records.find(login);
            if (validated == records.end())
            {
                state->nextRetryAt = nextRetry(state->requestAttempts);
                // Check unresolved members individually when next requested.
                // An unscoped batch 404 cannot confirm any particular login.
                if (status == 200 || status == 304 || status == 400 ||
                    status == 404)
                {
                    state->retryIndividually = true;
                }
                if (status == 304 && single)
                {
                    state->etag.clear();
                }
                continue;
            }

            state->record = std::move(validated->record);
            state->etag = validated->hasOriginalPayload
                              ? QString::fromUtf8(result.etag())
                              : QString{};
            state->ready = true;
            state->fetchedThisSession = true;
            if (this->saveChannelCache(login, validated->payload))
            {
                this->saveChannelMetadata(login, validated->payload);
            }
        }
    };

    std::move(request)
        .onSuccess(handle)
        .onError(handle)
        .finally([this, logins] {
            for (const auto &login : logins)
            {
                this->channelState(login)->requestInFlight = false;
            }
            this->requestQueue_.finish();
            this->commandsUpdated.invoke();
            this->pumpRequests();
        })
        .execute();
}

bool PotatCommands::saveChannelCache(const QString &login,
                                     const QByteArray &payload) const
{
    QSaveFile file(getApp()->getPaths().cacheFilePath(
        QStringLiteral("potat-channel-%1.json").arg(login)));
    if (!file.open(QIODevice::WriteOnly) ||
        file.write(payload) != payload.size())
    {
        return false;
    }
    return file.commit();
}

void PotatCommands::saveChannelMetadata(const QString &login,
                                        const QByteArray &payload) const
{
    const auto *state = this->channelState(login);
    if (state == nullptr)
    {
        return;
    }
    QSaveFile file(getApp()->getPaths().cacheFilePath(
        QStringLiteral("potat-channel-%1.meta.json").arg(login)));
    if (!file.open(QIODevice::WriteOnly))
    {
        return;
    }
    file.write(QJsonDocument(
                   potat::detail::channelMetadata(login, state->etag, payload))
                   .toJson(QJsonDocument::Compact));
    file.commit();
}

void PotatCommands::saveMetadata() const
{
    QSaveFile file(metadataPath());
    if (!file.open(QIODevice::WriteOnly))
    {
        return;
    }
    file.write(QJsonDocument(QJsonObject{{QStringLiteral("etag"), this->etag_}})
                   .toJson(QJsonDocument::Compact));
    file.commit();
}

}  // namespace chatterino
