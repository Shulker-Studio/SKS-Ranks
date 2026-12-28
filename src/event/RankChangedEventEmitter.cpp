#include "event/RankChangedEventEmitter.h"

#include "sks/ranks/RankChangedEvent.h"

#include "ll/api/event/Emitter.h"
#include "ll/api/event/EventBus.h"
#include "ll/api/mod/NativeMod.h"

#include <memory>

namespace sks::ranks {

namespace {

std::unique_ptr<ll::event::EmitterBase> rankChangedEmitterFactory();

class RankChangedEventEmitter final : public ll::event::Emitter<rankChangedEmitterFactory, RankChangedEvent> {};

std::unique_ptr<ll::event::EmitterBase> rankChangedEmitterFactory() {
    return std::make_unique<RankChangedEventEmitter>();
}

} // namespace

void registerRankChangedEventEmitter() {
    try {
        auto& bus = ll::event::EventBus::getInstance();
        if (!bus.hasEvent(ll::event::getEventId<RankChangedEvent>)) {
            bus.setEventEmitter<RankChangedEvent>(rankChangedEmitterFactory, ll::mod::NativeMod::current());
        }
    } catch (...) {}
}

} // namespace sks::ranks
