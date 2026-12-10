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

#include "gui-tools-settings.h"
#include "gui-tools.h"
#include "../gui-tool-tournament.h"
#include "../actions/gui-action-tournament.h"
#include "../../config-group-loader.h"

#include <base-elements/string-helper.h>
#include <config/adjudication-config.h>
#include <config/opening-config.h>
#include <config/pgn-config.h>
#include <tournament/tournament-config.h>
#include <tournament/tournament-file.h>

#include <algorithm>
#include <exception>
#include <format>
#include <utility>

namespace QaplaLlm {

namespace {

    using QaplaHelpers::ConfigData;
    using QaplaHelpers::IniFile;
    namespace Settings = QaplaTester::Settings;

    [[nodiscard]] bool contains(const std::vector<std::string>& list, const std::string& value) {
        return std::ranges::find(list, value) != list.end();
    }

    [[nodiscard]] bool isUnique(const std::string& groupName) {
        return Settings::Manager::instance().getGroupDefinitions().at(groupName).unique;
    }

    /**
     * @brief Sets a key, compared without case: the CLI writes keys in lower case, the GUI
     * keeps the case of an engine option's name ("option.Hash").
     */
    void setEntry(IniFile::Section& section, const std::string& key, const std::string& value) {
        const auto lowerKey = QaplaHelpers::to_lowercase(key);
        for (auto& [entryKey, entryValue] : section.entries) {
            if (QaplaHelpers::to_lowercase(entryKey) == lowerKey) {
                entryValue = value;
                return;
            }
        }
        section.addEntry(key, value);
    }

    /**
     * @brief The groups a call changes: every group that occurs once with a section in the
     * patch, and every group that occurs several times and is named in the arguments -- an empty
     * list of engines is a change too.
     */
    [[nodiscard]] std::vector<std::string> changedGroups(const SettingsArea& area,
        const ConfigData& patch, const QaplaTester::Json::JsonValue::Object& arguments) {
        std::vector<std::string> groups;
        for (const auto& groupName : area.scope.groups) {
            const bool named = isUnique(groupName)
                ? patch.getSectionList(groupName, area.id).has_value()
                : arguments.contains(groupName);
            if (named) {
                groups.push_back(groupName);
            }
        }
        return groups;
    }

    /**
     * @brief The settings now with the patch applied: a group that occurs once takes the keys
     * of the patch, a group that occurs several times is replaced, a global is overwritten.
     */
    [[nodiscard]] ConfigData mergePatch(const SettingsArea& area, ConfigData settings,
        const ConfigData& patch, const std::vector<std::string>& groups) {
        for (const auto& groupName : groups) {
            const auto patchSections = patch.getSectionList(groupName, area.id)
                .value_or(IniFile::SectionList{});
            if (!isUnique(groupName)) {
                settings.setSectionList(groupName, area.id, patchSections);
                continue;
            }
            auto current = settings.getSectionList(groupName, area.id)
                .value_or(IniFile::SectionList{});
            if (current.empty()) {
                settings.setSectionList(groupName, area.id, patchSections);
                continue;
            }
            for (const auto& [key, value] : patchSections.front().entries) {
                setEntry(current.front(), key, value);
            }
            settings.setSectionList(groupName, area.id, { current.front() });
        }

        // ConfigData keeps the global parameters as a list; rebuilt so a changed one is not
        // listed twice.
        ConfigData merged;
        for (const auto& [name, value] : settings.getGlobalParameters()) {
            const auto& patchGlobals = patch.getGlobalParameters();
            const bool changed = std::ranges::any_of(patchGlobals,
                [&](const auto& entry) { return entry.first == name; });
            if (!changed) {
                merged.addGlobalParameter(name, value);
            }
        }
        for (const auto& [name, value] : patch.getGlobalParameters()) {
            merged.addGlobalParameter(name, value);
        }
        for (const auto& groupName : area.scope.groups) {
            merged.setSectionList(groupName, area.id, settings.getSectionList(groupName, area.id)
                .value_or(IniFile::SectionList{}));
        }
        return merged;
    }

    /**
     * @brief What is checked: the changed groups and globals of the merged settings.
     *
     * An empty value is "not set" -- the GUI writes "file=" for an openings book nobody chose
     * yet -- and is left out, so that the definitions supply the default or ask for the value.
     * The groups the call does not change are not checked: an area that is not complete yet
     * must still accept a change to one of its parts.
     */
    [[nodiscard]] std::pair<Settings::JsonScope, ConfigData> checkedPart(const SettingsArea& area,
        const ConfigData& merged, const std::vector<std::string>& groups, const ConfigData& patch) {
        Settings::JsonScope scope{.globals = {}, .groups = groups, .excluded = area.scope.excluded};
        ConfigData part;
        for (const auto& [name, value] : patch.getGlobalParameters()) {
            scope.globals.push_back(name);
            part.addGlobalParameter(name, value);
        }
        for (const auto& groupName : groups) {
            for (auto section : merged.getSectionList(groupName, area.id)
                    .value_or(IniFile::SectionList{})) {
                std::erase_if(section.entries, [](const auto& entry) { return entry.second.empty(); });
                part.addSection(section);
            }
        }
        return { scope, part };
    }

    [[nodiscard]] GuiToolResult report(const SettingsArea& area) {
        return GuiToolResult{.success = true,
            .content = Settings::configDataToJson(area.scope, area.readSettings(), area.id).stringify()};
    }

    [[nodiscard]] GuiToolResult refuse(const std::string& reason) {
        return GuiToolResult{.success = false, .content = "Nothing was changed: " + reason};
    }

    [[nodiscard]] GuiToolResult callSettingsTool(const SettingsArea& area,
        const QaplaTester::Json::JsonValue& arguments) {
        if (!arguments.is_object()) {
            return refuse("the arguments must be a JSON object.");
        }
        const auto& argumentObject = arguments.as_object();
        if (argumentObject.empty()) {
            return report(area);
        }

        try {
            auto patch = Settings::jsonToConfigData(area.scope, argumentObject, area.id);
            if (area.preparePatch) {
                if (auto reason = area.preparePatch(patch)) {
                    return refuse(*reason);
                }
            }
            const auto groups = changedGroups(area, patch, argumentObject);
            auto merged = mergePatch(area, area.readSettings(), patch, groups);
            if (area.adjustMerged) {
                area.adjustMerged(merged, patch, groups, argumentObject);
            }

            auto [checkedScope, checkedData] = checkedPart(area, merged, groups, patch);
            auto parsed = Settings::parseScope(checkedScope, checkedData, area.id);
            if (area.checkGroups) {
                area.checkGroups(parsed, groups);
            }

            auto applied = area.applySettings(merged, groups, patch.getGlobalParameters());
            if (!applied.ok) {
                return refuse(applied.text);
            }
        }
        catch (const std::exception& e) {
            return refuse(e.what());
        }
        return report(area);
    }

    // ------------------------------------------------------------------
    // The tournament
    // ------------------------------------------------------------------

    /**
     * @brief Turns each named engine into the full section of the installed engine, with the
     * keys given for it on top. An engine is named by "conf" or by "name"; given both, "name"
     * renames it. An informal name is matched as configure_tournament matches it.
     */
    [[nodiscard]] std::optional<std::string> resolveTournamentEngines(ConfigData& patch) {
        const std::string id = QaplaTester::TournamentFile::id;
        const auto engines = patch.getSectionList("engine", id);
        if (!engines) {
            return std::nullopt;
        }

        IniFile::SectionList resolved;
        for (const auto& given : *engines) {
            const auto conf = given.getValue("conf");
            const auto name = given.getValue("name");
            if (!conf && !name) {
                return std::string("every engine needs \"conf\" or \"name\": the name of an "
                                   "installed engine.");
            }
            const auto lookup = conf ? *conf : *name;
            const auto outcome = resolveEngines({ lookup });
            if (!outcome.ambiguous.empty()) {
                return formatAmbiguousEngineNames(outcome.ambiguous);
            }
            if (outcome.resolved.empty()) {
                return std::format("no installed engine is called \"{}\".", lookup);
            }

            auto section = outcome.resolved.front().toSection("engine");
            section.changeOrAddEntry("id", id);
            section.eraseEntry("selected");
            for (const auto& [key, value] : given.entries) {
                if (key == "id" || key == "conf" || (key == "name" && !conf)) {
                    continue;
                }
                setEntry(section, key, value);
            }
            resolved.push_back(std::move(section));
        }
        patch.setSectionList("engine", id, resolved);
        return std::nullopt;
    }

    /**
     * @brief The keys an engine entry of the arguments names itself, lower case, in the spelling
     * of a section ("option_Hash" and "option.Hash" are both "option.hash").
     */
    [[nodiscard]] std::vector<std::string> givenEngineKeys(
        const QaplaTester::Json::JsonValue::Object& arguments, size_t index) {
        std::vector<std::string> keys;
        const auto engines = arguments.find("engine");
        if (engines == arguments.end() || !engines->second.is_array()) {
            return keys;
        }
        const auto& list = engines->second.as_array();
        if (index >= list.size() || !list[index].is_object()) {
            return keys;
        }
        for (const auto& [name, _] : list[index].as_object()) {
            auto key = QaplaHelpers::to_lowercase(name);
            if (key.starts_with("option_")) {
                key[std::string("option").size()] = '.';
            }
            keys.push_back(std::move(key));
        }
        return keys;
    }

    /**
     * @brief A global engine setting set by the call is in force for every engine.
     *
     * The state file's rule is that "each" only fills in what an engine does not say itself, and
     * every engine of the GUI says where it lives, how it is spoken to and so on. So the keys
     * the call sets in "each" are taken out of the engines -- except where the same call names
     * the key for an engine itself: that is the one exception the caller asked for.
     */
    void giveEachPrecedence(ConfigData& merged, const ConfigData& patch,
        const std::vector<std::string>& groups, const QaplaTester::Json::JsonValue::Object& arguments) {
        const std::string id = QaplaTester::TournamentFile::id;
        const auto eachPatch = patch.getSectionList("each", id);
        if (!contains(groups, "each") || !eachPatch || eachPatch->empty()) {
            return;
        }
        std::vector<std::string> eachKeys;
        for (const auto& [key, _] : eachPatch->front().entries) {
            if (key != "id") {
                eachKeys.push_back(QaplaHelpers::to_lowercase(key));
            }
        }

        auto engines = merged.getSectionList("engine", id).value_or(IniFile::SectionList{});
        for (size_t index = 0; index < engines.size(); ++index) {
            const auto given = givenEngineKeys(arguments, index);
            std::erase_if(engines[index].entries, [&](const auto& entry) {
                const auto key = QaplaHelpers::to_lowercase(entry.first);
                return contains(eachKeys, key) && !contains(given, key);
            });
        }
        merged.setSectionList("engine", id, engines);
    }

    /**
     * @brief Reads every changed group with the factory the tournament is built with, so that a
     * value the definitions accept but the tournament does not -- an unknown tournament type, an
     * opening order nobody knows -- is refused before anything changes.
     */
    void checkTournamentGroups(Settings::Manager& parsed, const std::vector<std::string>& groups) {
        if (contains(groups, "tournament")) {
            (void)QaplaTester::TournamentConfigFile::fromManager(parsed, "tournament");
        }
        if (contains(groups, "openings")) {
            (void)QaplaTester::OpeningConfig::fromManager(parsed, "openings");
        }
        if (contains(groups, "pgnoutput")) {
            (void)QaplaTester::PgnConfig::fromManager(parsed, "pgnoutput");
        }
        if (contains(groups, "draw")) {
            (void)QaplaTester::AdjudicationConfig::fromDrawManager(parsed, "draw");
        }
        if (contains(groups, "resign")) {
            (void)QaplaTester::AdjudicationConfig::fromResignManager(parsed, "resign");
        }
    }

    [[nodiscard]] Actions::ActionResult applyTournament(const ConfigData& settings,
        const std::vector<std::string>& groups, const IniFile::KeyValueMap& globals) {
        std::optional<uint32_t> concurrency;
        for (const auto& [name, value] : globals) {
            if (name == "concurrency") {
                concurrency = static_cast<uint32_t>(std::stoul(value));
            }
        }
        return Actions::applyTournamentSettings(settings, groups, concurrency);
    }

    [[nodiscard]] SettingsArea tournamentArea() {
        return SettingsArea{
            .toolName = "tournament_settings",
            .description =
                "Reads and sets every setting of the classic tournament, the same settings a "
                "tournament state file (.qtour) of qapla-engine-tester holds. Called without "
                "parameters it only reports them. Only the parameters given change; \"engine\" "
                "replaces the participants, each named by \"conf\" (or \"name\") as installed, "
                "with any engine setting on top. The answer is the complete configuration "
                "afterwards, as JSON with these parameter names. If one parameter is refused, "
                "nothing changes. While a tournament runs or stops, only concurrency can change.",
            .scope = Settings::JsonScope{
                .globals = {"concurrency"},
                .groups = {"tournament", "openings", "pgnoutput", "draw", "resign", "each", "engine"},
                // The state file itself: the GUI keeps it, see save_results and load_results.
                // A time control per engine: the GUI's tournament has one for all engines,
                // each_tc, and would drop an engine's own one without a word.
                .excluded = {"tournament_file", "tournament_append", "engine_tc"}},
            .id = QaplaTester::TournamentFile::id,
            .readSettings = [] { return Actions::tournamentSettingsState(); },
            .preparePatch = resolveTournamentEngines,
            .adjustMerged = giveEachPrecedence,
            .checkGroups = checkTournamentGroups,
            .applySettings = applyTournament};
    }

} // namespace

void registerSettingsTool(GuiToolRegistry& registry, SettingsArea area) {
    QaplaConfiguration::ensureSettingsRegistered();
    auto schema = QaplaTester::Settings::createScopeSchema(area.scope);
    auto toolName = area.toolName;
    auto description = area.description;
    registry.registerTool(GuiToolDefinition{
        .name = std::move(toolName),
        .description = std::move(description),
        .parametersSchema = std::move(schema),
        .handler = [area = std::move(area)](const QaplaTester::Json::JsonValue& arguments) {
            return callSettingsTool(area, arguments);
        },
        .remoteOnly = true});
}

void registerSettingsTools(GuiToolRegistry& registry) {
    registerSettingsTool(registry, tournamentArea());
}

} // namespace QaplaLlm
