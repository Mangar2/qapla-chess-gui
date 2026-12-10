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

#include "../gui-tool-registry.h"
#include "../actions/gui-action-types.h"

#include <base-elements/ini-file.h>
#include <cli/settings-json.h>

#include <functional>
#include <optional>
#include <string>
#include <vector>

/**
 * @file gui-tools-settings.h
 * @brief Remote-control tools that set every setting of an area, derived from the CLI's settings.
 *
 * An area -- the tournament, later the SPRT, the EPD run, ... -- is described by the setting
 * groups it is made of and by how its settings are read and taken in the form of a state file.
 * registerSettingsTool() makes the tool from that description: the schema comes from the
 * definitions in qapla-engine-tester's settings-definitions.cpp (see Settings::JsonScope), so a
 * key added there appears in the tool without a change here, and every call is checked against
 * the same definitions the CLI reads a state file with.
 *
 * A call is a patch: only the parameters named change. A group that may occur several times
 * ("engine") is replaced as a whole. The answer is the complete configuration afterwards, as a
 * JSON object with the parameter names of the schema; a call without parameters only reports it.
 * Nothing at all changes when one parameter is refused.
 */
namespace QaplaLlm {

/**
 * @brief An area whose settings are offered as one remote-control tool.
 */
struct SettingsArea {
    std::string toolName;               ///< e.g. "tournament_settings"
    std::string description;            ///< What the area is; the parameters describe themselves.
    QaplaTester::Settings::JsonScope scope;
    std::string id;                     ///< The id of the area's sections, e.g. "tournament".

    /** @brief The area's settings now, in the form of a state file, globals included. */
    std::function<QaplaHelpers::ConfigData()> readSettings;

    /**
     * @brief Completes a patch before it is checked, e.g. turns the engine names into the
     * engines' full sections. Returns why the patch cannot be used, or nothing.
     */
    std::function<std::optional<std::string>(QaplaHelpers::ConfigData& patch)> preparePatch{};

    /**
     * @brief Adjusts the settings after the patch was merged in, where groups depend on each
     * other: a global engine setting ("each") only reaches an engine that does not name the key
     * itself, so setting it has to take the key out of the engines. Gets the merged settings,
     * the patch, the changed groups and the call's arguments as given.
     */
    std::function<void(QaplaHelpers::ConfigData& merged, const QaplaHelpers::ConfigData& patch,
        const std::vector<std::string>& groups,
        const QaplaTester::Json::JsonValue::Object& arguments)> adjustMerged{};

    /**
     * @brief Checks what the definitions cannot: reads the named groups with the factories that
     * turn them into the area's configuration. Throws with the reason.
     */
    std::function<void(QaplaTester::Settings::Manager& parsed,
        const std::vector<std::string>& groups)> checkGroups{};

    /**
     * @brief Takes the settings: the merged sections, the groups among them that changed and
     * the global parameters of the patch.
     */
    std::function<Actions::ActionResult(const QaplaHelpers::ConfigData& settings,
        const std::vector<std::string>& groups,
        const QaplaHelpers::IniFile::KeyValueMap& globals)> applySettings;
};

/**
 * @brief Registers the tool of an area. Remote only: the chat has tools of its own.
 */
void registerSettingsTool(GuiToolRegistry& registry, SettingsArea area);

/**
 * @brief Registers the settings tool of every area: tournament_settings.
 */
void registerSettingsTools(GuiToolRegistry& registry);

} // namespace QaplaLlm
