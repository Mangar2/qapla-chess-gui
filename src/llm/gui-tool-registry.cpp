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

#include "gui-tool-registry.h"

#include "../ui-thread-wakeup.h"
#include "../ui-thread-watch.h"

#include <algorithm>

namespace QaplaLlm {

namespace {
    namespace Json = QaplaTester::Json;
}

GuiToolRegistry& GuiToolRegistry::instance() {
    static GuiToolRegistry registry;
    return registry;
}

void GuiToolRegistry::registerTool(GuiToolDefinition tool) {
    std::scoped_lock lock(toolsMutex_);
    tools_.push_back(std::move(tool));
}

bool GuiToolRegistry::hasTool(const std::string& name) const {
    std::scoped_lock lock(toolsMutex_);
    return std::ranges::any_of(tools_, [&](const auto& tool) { return tool.name == name; });
}

namespace {
    /** @brief The tool's schema with the parameters this origin may not use removed. */
    [[nodiscard]] Json::JsonValue schemaFor(const GuiToolDefinition& tool, CallOrigin origin) {
        if (origin == CallOrigin::Local || tool.localOnlyParameters.empty()
            || !tool.parametersSchema.contains("properties")) {
            return tool.parametersSchema;
        }
        auto schema = tool.parametersSchema;
        auto properties = Json::JsonValue::object();
        for (const auto& [name, value] : schema["properties"].as_object()) {
            if (std::ranges::find(tool.localOnlyParameters, name) == tool.localOnlyParameters.end()) {
                properties[name] = value;
            }
        }
        schema["properties"] = properties;
        return schema;
    }

    /** @brief The withheld parameter names a caller passed anyway, if any. */
    [[nodiscard]] std::vector<std::string> withheldParametersUsed(
        const GuiToolDefinition& tool, const std::string& argumentsJson) {
        std::vector<std::string> used;
        if (tool.localOnlyParameters.empty() || argumentsJson.empty()) {
            return used;
        }
        auto parsed = Json::JsonValue::try_parse(argumentsJson);
        if (!parsed || !parsed->is_object()) {
            return used;
        }
        for (const auto& name : tool.localOnlyParameters) {
            if (parsed->contains(name) && !parsed->at(name).is_null()) {
                used.push_back(name);
            }
        }
        return used;
    }
} // namespace

std::vector<ToolSpec> GuiToolRegistry::exportToolSpecs(CallOrigin origin) const {
    std::scoped_lock lock(toolsMutex_);
    std::vector<ToolSpec> specs;
    specs.reserve(tools_.size());
    for (const auto& tool : tools_) {
        if (tool.localOnly && origin == CallOrigin::Remote) {
            continue;
        }
        if (tool.remoteOnly && origin == CallOrigin::Local) {
            continue;
        }
        if (tool.unpublished) {
            continue;
        }
        specs.push_back(ToolSpec{
            .name = tool.name,
            .description = tool.description,
            .parametersSchemaJson = schemaFor(tool, origin).stringify()
        });
    }
    return specs;
}

GuiToolResult GuiToolRegistry::callTool(const std::string& name, const std::string& argumentsJson,
    CallOrigin origin) {
    std::chrono::milliseconds timeout;
    {
        std::scoped_lock lock(toolsMutex_);
        auto it = std::ranges::find_if(tools_, [&](const auto& tool) { return tool.name == name; });
        if (it == tools_.end()) {
            return GuiToolResult{.success = false, .content = "Unknown tool: " + name};
        }
        // Refused here rather than in the handler: the handler runs on the UI thread and would
        // have to know who called it, which is exactly the sort of thing the actions layer is
        // kept free of.
        if (origin == CallOrigin::Local && it->remoteOnly) {
            return GuiToolResult{.success = false,
                .content = "'" + name
                    + "' can only be used through the remote control, not from inside the "
                      "application window."};
        }
        if (origin == CallOrigin::Remote) {
            if (it->localOnly) {
                return GuiToolResult{.success = false,
                    .content = "'" + name
                        + "' can only be used from inside the application window, not through the "
                          "remote control."};
            }
            if (auto withheld = withheldParametersUsed(*it, argumentsJson); !withheld.empty()) {
                std::string names;
                for (const auto& parameter : withheld) {
                    names += (names.empty() ? "" : ", ") + parameter;
                }
                return GuiToolResult{.success = false,
                    .content = "Nothing was changed. " + names
                        + " opens a file dialog for the person at the window, which the remote "
                          "control cannot answer -- pass the path itself instead."};
            }
        }
        timeout = it->timeout;
    }

    QueuedCall call;
    call.name = name;
    call.argumentsJson = argumentsJson;
    auto result = enqueueAndWait(std::move(call), timeout, name);

    // A handler that had to wait for something did not wait: it handed the waiting back, and it
    // happens here, on the thread that made the call and is waiting anyway. The UI thread has
    // been free the whole time -- which is the point, since it is the thread that draws.
    if (!result.awaitOffUiThread) {
        return result;
    }
    result.awaitOffUiThread();

    if (!result.continuation) {
        return result;
    }
    QueuedCall completion;
    completion.name = name;
    completion.direct = std::move(result.continuation);
    return enqueueAndWait(std::move(completion), timeout, name);
}

GuiToolResult GuiToolRegistry::enqueueAndWait(
    QueuedCall call, std::chrono::milliseconds timeout, const std::string& name) {
    auto future = call.resultPromise.get_future();
    {
        std::scoped_lock lock(queueMutex_);
        queue_.push_back(std::move(call));
    }
    // processQueue() runs in the frame loop, which sleeps while the window is minimized.
    QaplaWindows::UiThreadWakeUp::request();

    if (future.wait_for(timeout) != std::future_status::ready) {
        return GuiToolResult{.success = false, .content = "Tool call to '" + name + "' timed out."};
    }
    return future.get();
}

bool GuiToolRegistry::hasPendingCalls() {
    std::scoped_lock lock(queueMutex_);
    return !queue_.empty();
}

void GuiToolRegistry::processQueue() {
    std::deque<QueuedCall> pending;
    {
        std::scoped_lock lock(queueMutex_);
        pending.swap(queue_);
    }

    for (auto& call : pending) {
        if (call.direct) {
            // The second half of a call that had to wait: no arguments to read, no tool to look
            // up, just the answer being finished off where the data lives.
            QaplaWindows::UiThreadWatch::Section section("tool:" + call.name);
            try {
                call.resultPromise.set_value(call.direct());
            } catch (const std::exception& ex) {
                call.resultPromise.set_value(GuiToolResult{.success = false,
                    .content = "Tool '" + call.name + "' failed after waiting: " + ex.what()});
            }
            continue;
        }

        std::function<GuiToolResult(const Json::JsonValue&)> handler;
        {
            std::scoped_lock lock(toolsMutex_);
            auto it = std::ranges::find_if(tools_, [&](const auto& tool) { return tool.name == call.name; });
            if (it != tools_.end()) {
                handler = it->handler;
            }
        }

        if (!handler) {
            call.resultPromise.set_value(GuiToolResult{.success = false, .content = "Unknown tool: " + call.name});
            continue;
        }

        // The two failures below are told apart deliberately, because they call for opposite
        // things from the caller and used to be reported as the same one.
        Json::JsonValue arguments;
        try {
            arguments = call.argumentsJson.empty() ? Json::JsonValue::object()
                                                   : Json::JsonValue::parse(call.argumentsJson);
        } catch (const std::exception& ex) {
            // Nothing has run yet, and the arguments really are the problem: rewriting them is
            // exactly the right response.
            call.resultPromise.set_value(GuiToolResult{.success = false,
                .content = "Invalid arguments for tool '" + call.name + "': " + ex.what()});
            continue;
        }

        GuiToolResult result;
        // Named so that a frame spent inside this handler is reported as this tool rather than as
        // "the GUI was slow" -- see QaplaWindows::UiThreadWatch.
        QaplaWindows::UiThreadWatch::Section section("tool:" + call.name);
        try {
            result = handler(arguments);
        } catch (const std::exception& ex) {
            // Anything escaping the handler is a fault inside the GUI the call reached into, not
            // a complaint about what was passed -- it reaches tools that take no arguments at
            // all. get_status and clear_result both reported "invalid arguments" for an
            // uninitialized SPRT configuration that had nothing to do with either, and a caller
            // told its arguments are wrong rewrites them and tries again, which is the one thing
            // that cannot help.
            //
            // Nor is it a clean failure: the handler threw part-way, so some of what was asked
            // for may already have happened. Saying only "it failed" invites a retry that then
            // applies the completed part twice. Argument problems the mapper detects before
            // running anything are the case above's kind and never reach here -- see
            // Api::Detail::problemsSentence().
            result = GuiToolResult{.success = false,
                .content = "The tool '" + call.name + "' failed part-way through: " + ex.what() +
                    " Some of it may already have taken effect -- check the current state before "
                    "calling it again."};
        }
        call.resultPromise.set_value(std::move(result));
    }
}

} // namespace QaplaLlm
