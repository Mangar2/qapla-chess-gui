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

#pragma once

#include <chrono>
#include <functional>

/**
 * @file
 * @brief Waking the frame loop while the window is minimized.
 *
 * A minimized window draws nothing, so the frame loop sleeps in the window system's event wait
 * instead of spinning. Everything that is handed to the UI thread from elsewhere -- a tool call of
 * the remote control, a change posted to UiUpdateQueue, a shutdown request -- would then wait
 * until the window is shown again. Whoever hands work over calls request(); the frame loop
 * installs a handler that ends its wait (glfwPostEmptyEvent), runs one frame and goes back to
 * sleep once nothing is left.
 *
 * Kept free of GLFW so the parts that hand work over can be tested without a window.
 */

namespace QaplaWindows {

class UiThreadWakeUp {
public:
    /**
     * @brief Installs what request() does. Called once by the frame loop, before anything can
     * hand work over; an empty function removes the handler again.
     */
    static void setHandler(std::function<void()> handler);

    /** @brief Asks the UI thread to run a frame soon. Callable from any thread, cheap. */
    static void request();
};

/**
 * @brief Whether the frame loop runs a frame while the window is minimized.
 *
 * @param hasWork Something waits for the UI thread: a tool call, a posted change, a shutdown.
 * @param sinceLastFrame Time since the last frame run while minimized.
 * @param housekeepingInterval The longest the loop sleeps without any work: autosave and the
 *        activity watch (GET /wait) run in the frame loop and have to run now and then even
 *        while nothing is asked for.
 */
[[nodiscard]] bool runFrameWhileMinimized(bool hasWork,
    std::chrono::steady_clock::duration sinceLastFrame,
    std::chrono::steady_clock::duration housekeepingInterval);

} // namespace QaplaWindows
