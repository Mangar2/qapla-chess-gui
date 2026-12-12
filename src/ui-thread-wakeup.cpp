/**
 * @license
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 *
 * @author Volker Böhm
 * @copyright Copyright (c) 2026 Volker Böhm
 */

#include "ui-thread-wakeup.h"

#include <mutex>
#include <utility>

namespace QaplaWindows {

namespace {

std::mutex& handlerMutex() {
    static std::mutex mutex;
    return mutex;
}

std::function<void()>& handler() {
    static std::function<void()> wakeUp;
    return wakeUp;
}

} // namespace

void UiThreadWakeUp::setHandler(std::function<void()> wakeUp) {
    std::scoped_lock lock(handlerMutex());
    handler() = std::move(wakeUp);
}

void UiThreadWakeUp::request() {
    std::scoped_lock lock(handlerMutex());
    if (handler()) {
        handler()();
    }
}

bool runFrameWhileMinimized(bool hasWork, std::chrono::steady_clock::duration sinceLastFrame,
    std::chrono::steady_clock::duration housekeepingInterval) {
    return hasWork || sinceLastFrame >= housekeepingInterval;
}

} // namespace QaplaWindows
