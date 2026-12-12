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

#include <catch2/catch_test_macros.hpp>

#include "llm/gui-tool-registry.h"
#include "ui-thread-wakeup.h"
#include "ui-update-queue.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>

using namespace QaplaLlm;
using QaplaWindows::UiThreadWakeUp;
namespace Json = QaplaTester::Json;

namespace {

    /**
     * The frame loop of a minimized window, reduced to what matters here: it sleeps until it is
     * woken or a long timeout passes, and runs the tool queue only if a call is waiting.
     */
    class MinimizedLoop {
    public:
        explicit MinimizedLoop(GuiToolRegistry& registry) : registry_(registry) {
            UiThreadWakeUp::setHandler([this]() {
                std::scoped_lock lock(mutex_);
                woken_ = true;
                wake_.notify_one();
            });
            thread_ = std::thread([this]() { run(); });
        }

        ~MinimizedLoop() {
            {
                std::scoped_lock lock(mutex_);
                stop_ = true;
                wake_.notify_one();
            }
            thread_.join();
            UiThreadWakeUp::setHandler({});
        }

        MinimizedLoop(const MinimizedLoop&) = delete;
        MinimizedLoop& operator=(const MinimizedLoop&) = delete;

        [[nodiscard]] int framesRun() const { return framesRun_.load(); }

    private:
        void run() {
            std::unique_lock lock(mutex_);
            while (!stop_) {
                // Far longer than any test may take: an answer can only come from being woken.
                wake_.wait_for(lock, std::chrono::seconds(30), [this]() { return woken_ || stop_; });
                woken_ = false;
                lock.unlock();
                if (registry_.hasPendingCalls()) {
                    registry_.processQueue();
                    ++framesRun_;
                }
                lock.lock();
            }
        }

        GuiToolRegistry& registry_;
        std::mutex mutex_;
        std::condition_variable wake_;
        bool woken_ = false;
        bool stop_ = false;
        std::atomic<int> framesRun_{0};
        std::thread thread_;
    };

    void registerEcho(GuiToolRegistry& registry) {
        registry.registerTool(GuiToolDefinition{
            .name = "echo",
            .description = "",
            .parametersSchema = Json::JsonValue::object(),
            .handler = [](const Json::JsonValue&) -> GuiToolResult {
                return GuiToolResult{.success = true, .content = "answered"};
            },
            .timeout = std::chrono::seconds(10)
        });
    }

}

TEST_CASE("A tool call wakes a sleeping frame loop and is answered at once", "[unit][ui-thread-wakeup]") {
    GuiToolRegistry registry;
    registerEcho(registry);
    MinimizedLoop loop(registry);

    const auto start = std::chrono::steady_clock::now();
    const auto result = registry.callTool("echo", "{}");
    const auto took = std::chrono::steady_clock::now() - start;

    REQUIRE(result.success);
    REQUIRE(result.content == "answered");
    // Woken, not timed out: the loop's own wait is 30 s.
    REQUIRE(took < std::chrono::seconds(2));
    REQUIRE(loop.framesRun() == 1);
    REQUIRE_FALSE(registry.hasPendingCalls());
}

TEST_CASE("A waiting tool call is visible until the queue has run", "[unit][ui-thread-wakeup]") {
    GuiToolRegistry registry;
    registerEcho(registry);
    REQUIRE_FALSE(registry.hasPendingCalls());

    std::atomic<bool> done{false};
    std::thread caller([&]() {
        (void)registry.callTool("echo", "{}");
        done.store(true);
    });
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!registry.hasPendingCalls() && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    REQUIRE(registry.hasPendingCalls());

    registry.processQueue();
    caller.join();
    REQUIRE(done.load());
    REQUIRE_FALSE(registry.hasPendingCalls());
}

TEST_CASE("A posted change wakes the frame loop", "[unit][ui-thread-wakeup]") {
    std::atomic<int> requests{0};
    UiThreadWakeUp::setHandler([&]() { ++requests; });

    QaplaWindows::UiUpdateQueue::instance().post([]() {});
    REQUIRE(requests.load() == 1);

    QaplaWindows::UiUpdateQueue::instance().applyAll();
    UiThreadWakeUp::setHandler({});
    // Without a handler a request does nothing, and does not fail.
    UiThreadWakeUp::request();
    REQUIRE(requests.load() == 1);
}

TEST_CASE("A minimized window runs a frame for work or for housekeeping only", "[unit][ui-thread-wakeup]") {
    using std::chrono::seconds;
    REQUIRE(QaplaWindows::runFrameWhileMinimized(true, seconds(0), seconds(10)));
    REQUIRE_FALSE(QaplaWindows::runFrameWhileMinimized(false, seconds(3), seconds(10)));
    REQUIRE(QaplaWindows::runFrameWhileMinimized(false, seconds(10), seconds(10)));
    REQUIRE(QaplaWindows::runFrameWhileMinimized(false, seconds(25), seconds(10)));
}
