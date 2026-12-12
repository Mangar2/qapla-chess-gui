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

#include "remote-control-server.h"

#include "../callback-manager.h"
#include "../os-helpers.h"
#include "../ui-thread-wakeup.h"
#include "../ui-thread-watch.h"

#include "activity-watch.h"
#include "gui-tool-registry.h"
#include "lm-studio-client.h"

#include <base-elements/qapla-json.h>

#include <httplib.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <ctime>
#include <filesystem>
#include <format>
#include <fstream>
#include <optional>
#include <system_error>
#include <thread>

namespace QaplaLlm {

namespace {

    constexpr const char* LOOPBACK = "127.0.0.1";

    /** @brief Keeps the on-screen log from growing without bound over a long session. */
    [[nodiscard]] std::string localTimeText() {
        auto now = std::chrono::system_clock::now();
        auto asTime = std::chrono::system_clock::to_time_t(now);
        std::tm parts{};
#ifdef _WIN32
        localtime_s(&parts, &asTime);
#else
        localtime_r(&asTime, &parts);
#endif
        return std::format("{:02}:{:02}:{:02}", parts.tm_hour, parts.tm_min, parts.tm_sec);
    }

    [[nodiscard]] std::string jsonError(const std::string& message) {
        auto object = QaplaTester::Json::JsonValue::object();
        object["ok"] = false;
        object["content"] = message;
        return object.stringify();
    }

    /** @brief The default and the bounds for a caller's own wait limit, in seconds. */
    constexpr long DEFAULT_WAIT_SECONDS = 300;
    constexpr long MIN_WAIT_SECONDS = 1;
    constexpr long MAX_WAIT_SECONDS = 3600;

    [[nodiscard]] std::optional<Actions::Activity> activityFromName(const std::string& name) {
        if (name == "tournament") {
            return Actions::Activity::Tournament;
        }
        if (name == "sprt") {
            return Actions::Activity::Sprt;
        }
        if (name == "epd") {
            return Actions::Activity::Epd;
        }
        if (name == "clop") {
            return Actions::Activity::Clop;
        }
        if (name == "analysis") {
            return Actions::Activity::Analysis;
        }
        return std::nullopt;
    }

    /**
     * @brief The caller's limit, clamped.
     *
     * Clamped at the top because an unbounded wait is indistinguishable from a hung one, and at
     * the bottom because a wait of zero is a poll wearing a wait's clothes.
     */
    [[nodiscard]] std::chrono::milliseconds waitTimeoutOf(const httplib::Request& request) {
        long seconds = DEFAULT_WAIT_SECONDS;
        if (request.has_param("timeout")) {
            try {
                seconds = std::stol(request.get_param_value("timeout"));
            } catch (const std::exception&) {
                seconds = DEFAULT_WAIT_SECONDS;
            }
        }
        seconds = std::clamp(seconds, MIN_WAIT_SECONDS, MAX_WAIT_SECONDS);
        return std::chrono::seconds(seconds);
    }

    /**
     * @brief Writes the bound port into the configuration directory, and says where.
     *
     * The stdout line above it is for a person reading a log. This file is for a program: a test
     * harness that starts the GUI with --remote-control-port=0 has to learn which port it got,
     * and stdout is not dependable for that -- on Windows the executable is a GUI subsystem
     * binary, so a parent without a console gets nothing at all. The configuration directory is
     * the natural place: the caller chose it with --config-dir, so it already knows where to
     * look, and a fresh one per run means a leftover file from a killed session cannot be
     * mistaken for this one's.
     *
     * @return The file written, or an empty path when it could not be.
     */
    std::filesystem::path writePortFile(int port) {
        std::error_code error;
        std::filesystem::path directory(QaplaHelpers::OsHelpers::getConfigDirectory());
        std::filesystem::create_directories(directory, error);
        if (error) {
            return {};
        }

        auto path = directory / "remote-control.port";
        std::ofstream out(path, std::ios::trunc);
        if (!out) {
            return {};
        }
        out << port << '\n';
        return out ? path : std::filesystem::path{};
    }

} // namespace

struct RemoteControlServer::Impl {
    httplib::Server server;
    std::thread worker;

    /**
     * @brief Set by the worker just before it returns. Read by stop() -- see the note there.
     *
     * std::thread cannot be asked whether it has finished, only joined, and joining is exactly
     * what must not happen unconditionally here.
     */
    std::atomic<bool> workerFinished{false};

    RemoteControlOptions options;
    int boundPort = 0;

    /** @brief Set by POST /shutdown, read by the frame loop -- see isShutdownRequested(). */
    std::atomic<bool> shutdownRequested{false};

    /** @brief The file the bound port was written to, so stop() can take it away again. */
    std::filesystem::path portFile;

    [[nodiscard]] bool isAuthorized(const httplib::Request& request) const {
        if (options.token.empty()) {
            return true;
        }
        auto header = request.get_header_value("Authorization");
        return header == "Bearer " + options.token;
    }

    /**
     * @brief Runs one tool and answers with its result, logging it either way.
     *
     * The blocking is deliberate and is the whole contract: callTool() hands the call to the UI
     * thread and waits for it, so the response body describes what the GUI has actually done, not
     * what it has been asked to do. A caller can act on the answer immediately -- see the abrupt
     * stop in gui-action-tournament.cpp for what reporting an intention instead used to cost.
     */
    void runTool(const std::string& name, const std::string& argumentsJson,
        httplib::Response& response) {
        auto result =
            GuiToolRegistry::instance().callTool(name, argumentsJson, CallOrigin::Remote);

        // Told, not stored. Whoever wants to show this registered for it; this server has no
        // idea whether anybody did, and no log of its own to keep in step.
        QaplaWindows::StaticCallbacks::remoteCall().invokeAll(
            QaplaWindows::RemoteCallEntry{.time = localTimeText(),
                .toolName = name,
                .arguments = argumentsJson,
                .success = result.success,
                .content = result.content,
                .renderWidget = result.renderWidget});

        auto object = QaplaTester::Json::JsonValue::object();
        object["ok"] = result.success;
        object["content"] = result.content;
        response.set_content(object.stringify(), "application/json");
    }
};

RemoteControlServer::RemoteControlServer() : impl_(std::make_unique<Impl>()) {
}

RemoteControlServer::~RemoteControlServer() {
    stop();
}

RemoteControlServer& RemoteControlServer::instance() {
    static RemoteControlServer instance;
    return instance;
}

bool RemoteControlServer::start(const RemoteControlOptions& options) {
    if (isRunning()) {
        return false;
    }
    impl_->options = options;

    impl_->server.Get("/health", [](const httplib::Request&, httplib::Response& response) {
        // Answers off the server thread without ever entering the tool queue, so it stays a
        // truthful "the process is alive" even while the UI thread is busy with a long call.
        auto object = QaplaTester::Json::JsonValue::object();
        object["ok"] = true;

        // And how alive: the frame timings ride along, for the same reason they can. A caller
        // watching a long call can see whether the window is still drawing or has stopped, and a
        // test can read afterwards whether anything blocked the UI thread and what it was. See
        // QaplaWindows::UiThreadWatch.
        auto watch = QaplaWindows::UiThreadWatch::instance().report();
        auto frames = QaplaTester::Json::JsonValue::object();
        frames["count"] = static_cast<double>(watch.frames);
        frames["stalls"] = static_cast<double>(watch.stalls);
        frames["stall_threshold_ms"] = static_cast<double>(
            QaplaWindows::UiThreadWatch::stallThreshold().count());
        frames["worst_frame_ms"] = watch.worstFrameMs;
        // What the thread waited for on purpose is not in worst_frame_ms; reported beside it so
        // that a long frame can still be told from a long wait. See UiThreadWatch::Waiting.
        frames["worst_frame_waited_ms"] = watch.worstFrameWaitedMs;
        frames["waited_ms"] = watch.waitedMs;
        frames["worst_section"] = watch.worstSection;
        // The worst frame in full, so a caller that fails a test on a stall can say where the
        // time went instead of only how much of it there was.
        auto sections = QaplaTester::Json::JsonValue::object();
        for (const auto& section : watch.worstFrameSections) {
            auto times = QaplaTester::Json::JsonValue::object();
            times["self_ms"] = section.time.selfMs;
            times["total_ms"] = section.time.totalMs;
            sections[section.name] = times;
        }
        frames["worst_frame_sections"] = sections;
        // Every millisecond of the frame belongs to one section or to none; what is left over
        // says the breakdown does not add up. See UiThreadWatch::Stall::residualMs.
        frames["worst_frame_unnamed_ms"] = watch.worstFrameUnnamedMs;
        frames["worst_frame_residual_ms"] = watch.worstFrameResidualMs;
        frames["elapsed_ms"] = watch.elapsedMs;
        frames["work_ms"] = watch.workMs;
        frames["current_frame_ms"] = watch.currentFrameMs;
        frames["current_section"] = watch.currentSection;
        object["frames"] = frames;

        response.set_content(object.stringify(), "application/json");
    });

    impl_->server.Get("/tools", [this](const httplib::Request& request, httplib::Response& response) {
        if (!impl_->isAuthorized(request)) {
            response.status = 401;
            response.set_content(jsonError("Unauthorized."), "application/json");
            return;
        }
        // The exact shape the local chat sends to LM Studio -- one description of the tools, not
        // two that could drift apart -- minus what only makes sense with a person at the window
        // (see CallOrigin).
        response.set_content(
            toolSpecsToJson(GuiToolRegistry::instance().exportToolSpecs(CallOrigin::Remote)),
            "application/json");
    });

    impl_->server.Post("/tools/:name",
        [this](const httplib::Request& request, httplib::Response& response) {
            if (!impl_->isAuthorized(request)) {
                response.status = 401;
                response.set_content(jsonError("Unauthorized."), "application/json");
                return;
            }
            auto name = request.path_params.at("name");
            if (!GuiToolRegistry::instance().hasTool(name)) {
                response.status = 404;
                response.set_content(jsonError("No such tool: " + name), "application/json");
                return;
            }
            // A tool that exists but is not for remote callers is answered by runTool() with a
            // 200 and ok:false, not a 404 -- it is a refusal with a reason, not a wrong address,
            // and the reason belongs where every other tool refusal goes.
            impl_->runTool(name, request.body, response);
        });

    impl_->server.Get("/wait", [this](const httplib::Request& request, httplib::Response& response) {
        if (!impl_->isAuthorized(request)) {
            response.status = 401;
            response.set_content(jsonError("Unauthorized."), "application/json");
            return;
        }
        auto activity = activityFromName(request.get_param_value("type"));
        if (!activity) {
            response.status = 400;
            response.set_content(
                jsonError("Pass type=tournament, type=sprt, type=epd, type=clop or "
                    "type=analysis."),
                "application/json");
            return;
        }

        // The one call that is meant to take a long time. It holds this connection and this
        // server thread and nothing else -- the UI thread is untouched throughout, so the
        // application stays as responsive to the person watching it as it ever was, and waits on
        // the other two activities are unaffected.
        auto waited = ActivityWatch::instance().waitUntilIdle(*activity, waitTimeoutOf(request));

        // The state as it now stands, gathered after waking rather than described from the
        // snapshot: a caller woken by a finished SPRT test wants the decision, and this is the
        // same text -- results included -- that get_status would give it in a second round-trip
        // it should not have to make.
        auto arguments = QaplaTester::Json::JsonValue::object();
        arguments["type"] = request.get_param_value("type");
        auto status = GuiToolRegistry::instance().callTool(
            "get_status", arguments.stringify(), CallOrigin::Remote);

        auto object = QaplaTester::Json::JsonValue::object();
        object["ok"] = true;
        object["reason"] = waitReasonName(waited.reason);
        object["run"] = static_cast<double>(waited.snapshot.run);
        object["revision"] = static_cast<double>(waited.snapshot.revision);
        object["content"] = status.content;
        response.set_content(object.stringify(), "application/json");
    });

    impl_->server.Get("/status", [this](const httplib::Request& request, httplib::Response& response) {
        if (!impl_->isAuthorized(request)) {
            response.status = 401;
            response.set_content(jsonError("Unauthorized."), "application/json");
            return;
        }
        // Sugar, not a second implementation: the overview a caller wants here is exactly what
        // get_status answers with no arguments.
        impl_->runTool("get_status", "{}", response);
    });

    impl_->server.Get("/state", [this](const httplib::Request& request, httplib::Response& response) {
        if (!impl_->isAuthorized(request)) {
            response.status = 401;
            response.set_content(jsonError("Unauthorized."), "application/json");
            return;
        }

        // The same facts /status reports as sentences, as data. get_state is a tool only in the
        // sense that it runs through the queue on the UI thread; it is deliberately not published
        // to anyone (see GuiToolDefinition::unpublished), because this endpoint is its caller.
        auto result =
            GuiToolRegistry::instance().callTool("get_state", "{}", CallOrigin::Remote);

        auto object = QaplaTester::Json::JsonValue::object();
        object["ok"] = result.success;
        if (result.success) {
            // Inlined rather than nested as a string: the handler built this JSON, so a caller
            // should not have to parse a value out of a value.
            auto parsed = QaplaTester::Json::JsonValue::parse(result.content);
            object["activities"] = parsed.contains("activities")
                ? parsed.at("activities")
                : QaplaTester::Json::JsonValue::object();
        } else {
            object["content"] = result.content;
        }
        response.set_content(object.stringify(), "application/json");
    });

    impl_->server.Post("/shutdown", [this](const httplib::Request& request, httplib::Response& response) {
        if (!impl_->isAuthorized(request)) {
            response.status = 401;
            response.set_content(jsonError("Unauthorized."), "application/json");
            return;
        }

        // Only a flag: the frame loop closes the window, on the UI thread, exactly as the close
        // button does -- see isShutdownRequested(). Answering before that has happened is not a
        // half-truth but the only honest thing available, since the connection dies with the
        // process it is asking to end; the caller's real confirmation is the process exiting.
        impl_->shutdownRequested.store(true, std::memory_order_release);
        // The frame loop reads the flag, and it sleeps while the window is minimized.
        QaplaWindows::UiThreadWakeUp::request();

        auto object = QaplaTester::Json::JsonValue::object();
        object["ok"] = true;
        object["content"] = std::string("Closing the application.");
        response.set_content(object.stringify(), "application/json");
    });

    // Bound here rather than inside the worker so a port that is already taken is an answer this
    // function can give, instead of a silent failure the user only notices by nothing responding.
    // Port 0 asks the OS for a free one; port() then reports which, so a caller that does not
    // care about the number does not have to gamble on one being free.
    impl_->boundPort = options.port == 0 ? impl_->server.bind_to_any_port(LOOPBACK)
                                         : (impl_->server.bind_to_port(LOOPBACK, options.port)
                                                   ? options.port
                                                   : 0);
    if (impl_->boundPort <= 0) {
        impl_->boundPort = 0;
        return false;
    }
    impl_->portFile = writePortFile(impl_->boundPort);

    // A new serving session starts without the previous one's shutdown request -- see
    // isShutdownRequested(). Within one session the flag latches.
    impl_->shutdownRequested.store(false, std::memory_order_release);

    impl_->workerFinished.store(false);
    impl_->worker = std::thread([this]() {
        impl_->server.listen_after_bind();
        impl_->workerFinished.store(true);
    });

    // Waited for, not assumed: httplib's stop() is a no-op while the server has not started
    // listening yet (it checks is_running_ before touching the socket), so a start immediately
    // followed by a stop would leave the worker listening forever with nothing left to tell it
    // otherwise -- and the join below it would never return.
    impl_->server.wait_until_ready();
    if (!impl_->server.is_running()) {
        if (impl_->worker.joinable()) {
            impl_->worker.join();
        }
        impl_->boundPort = 0;
        return false;
    }
    return true;
}

void RemoteControlServer::stop() {
    if (impl_->boundPort == 0) {
        return;
    }
    // Before the server: a handler parked in a wait would otherwise hold the thread this function
    // is about to join, for as long as its caller's timeout -- and would tell that caller nothing
    // about why it stopped being answered.
    ActivityWatch::instance().cancelWaits();
    impl_->server.stop();

    // Reported as stopped before the join, not after: the channel is closed either way, and the
    // window redraws during the wait below.
    impl_->boundPort = 0;

    // Taken away with the channel it described. Failure is nothing to report: the file says
    // where the server was, and the server is gone either way.
    if (!impl_->portFile.empty()) {
        std::error_code error;
        std::filesystem::remove(impl_->portFile, error);
        impl_->portFile.clear();
    }

    // The join cannot simply be waited on, because this runs on the UI thread (the "End remote
    // control" button calls it) and so does GuiToolRegistry::processQueue(). A request that is
    // inside a tool handler right now is blocked in callTool(), waiting for this very thread to
    // drain that queue; joining first means each waits for the other until the tool's own timeout
    // expires -- up to two minutes of a frozen window, which is what the user saw and killed.
    //
    // So the queue is drained while waiting. The pending call completes, its handler returns, the
    // request finishes, the worker leaves listen(), and the join is immediate.
    using Clock = std::chrono::steady_clock;
    const auto deadline = Clock::now() + std::chrono::seconds(10);
    while (!impl_->workerFinished.load() && Clock::now() < deadline) {
        GuiToolRegistry::instance().processQueue();
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }

    // Joined regardless once the deadline passes: callTool() times out on its own, so this
    // returns even in the case the drain above could not resolve.
    if (impl_->worker.joinable()) {
        impl_->worker.join();
    }
}

bool RemoteControlServer::isRunning() const {
    return impl_->boundPort != 0;
}

int RemoteControlServer::port() const {
    return impl_->boundPort;
}

bool RemoteControlServer::isShutdownRequested() const {
    return impl_->shutdownRequested.load(std::memory_order_acquire);
}

} // namespace QaplaLlm
