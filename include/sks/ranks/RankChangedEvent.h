#pragma once

#include "sks/ranks/RankTypes.h"

#include "ll/api/event/Event.h"
#include "ll/api/event/EventId.h"

#include <string>
#include <utility>

namespace sks::ranks {

class RankChangedEvent final : public ll::event::Event {
public:
    RankChangedEvent(std::string xuid, RankChangeAction action) : mXuid(std::move(xuid)), mAction(action) {}

    [[nodiscard]] std::string const& xuid() const noexcept { return mXuid; }
    [[nodiscard]] RankChangeAction   action() const noexcept { return mAction; }

    [[nodiscard]] ll::event::EventId getId() const override { return ll::event::getEventId<RankChangedEvent>; }

private:
    std::string      mXuid;
    RankChangeAction mAction;
};

} // namespace sks::ranks
