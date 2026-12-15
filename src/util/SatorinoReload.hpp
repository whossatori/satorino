// SPDX-License-Identifier: MIT

#pragma once

#include <QStringList>

#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <vector>

namespace chatterino {
class Channel;
}

namespace chatterino::satorino {

struct ReloadPlan {
    bool channel;
    bool subscriber;
    bool globalBadges;
};

inline ReloadPlan reloadPlan(const std::vector<QString> &arguments)
{
    if (!arguments.empty() && arguments.front() == "channel")
    {
        return {true, false, false};
    }
    if (!arguments.empty() && arguments.front() == "subscriber")
    {
        return {false, true, false};
    }
    return {true, true, true};
}

// One scope around synchronous dispatch. Nested split-header actions join
// the outer hotkey. Only individual tickets travel through async callbacks.
class ReloadScope
{
    struct Group {
        std::function<void(QString)> publish;
        std::mutex mutex;
        QStringList failures;
        bool started = false;

        ~Group()
        {
            if (this->started)
            {
                this->failures.removeDuplicates();
                this->failures.sort();
                this->publish(this->failures.isEmpty()
                                  ? QStringLiteral("all emotes and badges have been reloaded")
                                  : QStringLiteral("Reload failed: ") +
                                        this->failures.join(", "));
            }
        }
    };

public:
    class Ticket
    {
    public:
        Ticket(std::shared_ptr<Group> group, QString provider)
            : group_(std::move(group))
            , provider_(std::move(provider))
        {
        }

        // Dropped callbacks (including cancelled pagination) fail closed.
        ~Ticket()
        {
            if (!this->ok_)
            {
                std::lock_guard lock(this->group_->mutex);
                this->group_->failures.append(this->provider_);
            }
        }

        // These channel APIs use 404 for a channel with no emotes.
        void emoteError(std::optional<int> status)
        {
            if (status == 404)
            {
                this->succeed();
            }
        }

        void succeed()
        {
            this->ok_ = true;
        }

    private:
        std::shared_ptr<Group> group_;
        QString provider_;
        std::atomic_bool ok_{false};
    };

    explicit ReloadScope(const std::shared_ptr<Channel> &channel);
    ReloadScope(bool enabled, std::function<void(QString)> publish)
        : previous_(current_)
    {
        if (enabled && !current_)
        {
            this->group_ = std::make_shared<Group>();
            this->group_->publish = std::move(publish);
            current_ = this;
        }
    }

    ReloadScope(const ReloadScope &) = delete;
    ReloadScope &operator=(const ReloadScope &) = delete;
    ~ReloadScope()
    {
        current_ = this->previous_;
    }

    static bool active()
    {
        return current_ != nullptr;
    }

    static std::shared_ptr<Ticket> track(const QString &provider)
    {
        if (!current_)
        {
            return {};
        }
        current_->group_->started = true;
        return std::make_shared<Ticket>(current_->group_, provider);
    }

private:
    static inline thread_local ReloadScope *current_ = nullptr;
    ReloadScope *previous_;
    std::shared_ptr<Group> group_;
};

using ReloadTicket = std::shared_ptr<ReloadScope::Ticket>;

}  // namespace chatterino::satorino
