/**
 * @license
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.

 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.

 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 *
 * @author Volker Böhm
 * @copyright Copyright (c) 2025 Volker Böhm
 */

#include "ui-thread-watch.h"
#include "sprt-tournament-data.h"
#include "imgui-sprt-configuration.h"
#include "configuration.h"
#include "config-group-loader.h"
#include "tournament-config-sections.h"
#include "snackbar.h"
#include "imgui-concurrency.h"

#include <sprt/sprt-manager.h>
#include <sprt/sprt-calculation.h>
#include <sprt/sprt-tournament-file.h>

#include <game-manager/game-manager-pool.h>
#include <engine-handling/engine-option.h>
#include <engine-handling/engine-worker-factory.h>

#include <base-elements/ini-file.h>
#include <base-elements/string-helper.h>

#include <opening/pgn-io.h>
#include <opening/pgn-save.h>

#include <algorithm>
#include <format>

using namespace QaplaTester;
using namespace QaplaWindows;

SprtTournamentData::SprtTournamentData() : 
    boardWindowList_("SPRT Tournament"),
    resultTable_(
            "TournamentResult",
            ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_ScrollX | ImGuiTableFlags_ScrollY,
            std::vector<ImGuiTable::ColumnDef>{
                { .name = "Engine in Test", .flags = ImGuiTableColumnFlags_WidthFixed, .width = 150.0F, .compute = true },
                { .name = "Engine to Compare", .flags = ImGuiTableColumnFlags_WidthFixed, .width = 150.0F, .compute = true },
                { .name = "Rating", .flags = ImGuiTableColumnFlags_WidthFixed, .width = 50.0F, .alignRight = true },
                { .name = "Games", .flags = ImGuiTableColumnFlags_WidthFixed, .width = 50.0F, .alignRight = true }
            }
        ),
    sprtTable_(
            "SprtResult",
            ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_ScrollX | ImGuiTableFlags_ScrollY,
            std::vector<ImGuiTable::ColumnDef>{
                { .name = "Type", .flags = ImGuiTableColumnFlags_WidthFixed, .width = 100.0F, .compute = true },
                { .name = "Status", .flags = ImGuiTableColumnFlags_WidthFixed, .width = 70.0F, .compute = true },
                { .name = "Engine in Test", .flags = ImGuiTableColumnFlags_WidthFixed, .width = 150.0F, .compute = true },
                { .name = "Engine to Compare", .flags = ImGuiTableColumnFlags_WidthFixed, .width = 150.0F, .compute = true },
                { .name = "Result", .flags = ImGuiTableColumnFlags_WidthFixed, .width = 200.0F, .compute = true }
            }
        ),
    montecarloTable_(
            "MonteCarloResult",
            ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_ScrollX | ImGuiTableFlags_ScrollY,
            std::vector<ImGuiTable::ColumnDef>{
                { .name = "Elo Diff", .flags = ImGuiTableColumnFlags_WidthFixed, .width = 80.0F, .alignRight = true },
                { .name = "No Decision %", .flags = ImGuiTableColumnFlags_WidthFixed, .width = 120.0F, .alignRight = true },
                { .name = "H0 Accepted %", .flags = ImGuiTableColumnFlags_WidthFixed, .width = 120.0F, .alignRight = true },
                { .name = "H1 Accepted %", .flags = ImGuiTableColumnFlags_WidthFixed, .width = 120.0F, .alignRight = true },
                { .name = "Avg Games", .flags = ImGuiTableColumnFlags_WidthFixed, .width = 100.0F, .alignRight = true }
            }
        ),
    engineSelect_(std::make_unique<ImGuiEngineSelect>()),
    tournamentOpening_(std::make_unique<ImGuiTournamentOpening>()),
    tournamentPgn_(std::make_unique<ImGuiTournamentPgn>()),
    tournamentAdjudication_(std::make_unique<ImGuiTournamentAdjudication>()),
    globalSettings_(std::make_unique<ImGuiEngineGlobalSettings>()),
    sprtConfiguration_(std::make_unique<ImGuiSprtConfiguration>()),
    sprtManager_(std::make_unique<SprtManager>()),
    sprtConfig_(std::make_unique<SprtConfig>()),
    imguiConcurrency_(std::make_unique<ImGuiConcurrency>())
{
    ImGuiEngineSelect::Options options;
    options.allowGauntletEdit = true;
    options.allowPonderEdit = true;
    options.allowTimeControlEdit = true;
    options.allowTraceLevelEdit = true;
    options.allowRestartOptionEdit = true;
    options.allowMultipleSelection = true;
    engineSelect_->setOptions(options);

    tournamentOpening_->setId("sprt-tournament");
    tournamentPgn_->setId("sprt-tournament");
    tournamentAdjudication_->setId("sprt-tournament");
    globalSettings_->setId("sprt-tournament");
    sprtConfiguration_->setId("sprt-tournament");
    sprtConfiguration_->setConfig(sprtConfig_.get());

    sprtConfig_->eloH0 = 0.0F;
    sprtConfig_->eloH1 = 3.0F;
    sprtConfig_->alpha = 0.05;
    sprtConfig_->beta = 0.05;
    sprtConfig_->maxGames = 100000;

    setupCallbacks();
    loadEngineSelectionConfig();
    tournamentOpening_->loadConfiguration();
    tournamentPgn_->loadConfiguration();
    tournamentAdjudication_->loadConfiguration();
    sprtConfiguration_->loadConfiguration();
    loadGlobalSettingsConfig();
    loadTournament();

    // Register poll callback
    pollCallbackHandle_ = StaticCallbacks::poll().registerCallback(
        [this]() {
            this->pollData();
        }
    );
}

SprtTournamentData::~SprtTournamentData() = default;


void SprtTournamentData::setGameManagerPool(const std::shared_ptr<GameManagerPool>& pool) {
    poolAccess_ = GameManagerPoolAccess(pool);
    boardWindowList_.setPoolAccess(poolAccess_);
    imguiConcurrency_->setPoolAccess(poolAccess_);
}

void SprtTournamentData::setupCallbacks() {
    engineSelect_->setConfigurationChangedCallback(
        [this](const std::vector<ImGuiEngineSelect::EngineConfiguration>& configurations) {
            engineConfigurations_ = configurations;
        }
    );

    globalSettings_->setConfigurationChangedCallback(
        [this](const QaplaTester::EngineGlobalConfig& settings) {
            eachEngineConfig_ = settings;
        }
    );

    globalSettings_->setTimeControlChangedCallback(
        [this](const ImGuiEngineGlobalSettings::TimeControlSettings& settings) {
            eachEngineConfig_.timeControl = settings.timeControl;
        }
    );

    // Message callback to handle external messages
    messageCallbackHandle_ = StaticCallbacks::message().registerCallback(
        [this](const std::string& msg) {
            if (msg == "switch_to_sprt_view") {
                this->activateBoardView(0);
            }
        }
    );
}

void SprtTournamentData::setEngineConfigurations(const std::vector<ImGuiEngineSelect::EngineConfiguration>& configurations) {
    engineConfigurations_ = configurations;
}

void SprtTournamentData::loadEngineSelectionConfig() {
    auto sections = QaplaConfiguration::Configuration::instance()
        .getConfigData().getSectionList("engine", "sprt-tournament")
        .value_or(std::vector<QaplaHelpers::IniFile::Section>{});
    engineSelect_->setId("sprt-tournament");
    engineSelect_->setEnginesConfiguration(sections);
}

void SprtTournamentData::loadGlobalSettingsConfig() {
    auto& config = QaplaConfiguration::Configuration::instance();
    
    // Load time control settings first: a state file has no timecontroloptions section and
    // carries its time control in "each" instead, so that one has to be applied last to win
    // over the time control left over from the previously loaded tournament.
    auto timeControlSections = config.getConfigData().getSectionList("timecontroloptions", "sprt-tournament")
        .value_or(std::vector<QaplaHelpers::IniFile::Section>{});
    globalSettings_->setId("sprt-tournament");
    globalSettings_->setTimeControlConfiguration(timeControlSections);

    auto globalSections = config.getConfigData().getSectionList("each", "sprt-tournament")
        .value_or(std::vector<QaplaHelpers::IniFile::Section>{});
    globalSettings_->setGlobalConfiguration(globalSections);
}

void SprtTournamentData::updateTournamentResults() {
    if (sprtManager_) {
        auto section = sprtManager_->getSection();
        if (section.has_value()) {
            QaplaConfiguration::Configuration::instance().getConfigData().setSectionList(
                "round", "sprt-tournament", { *section });
        } else {
            QaplaConfiguration::Configuration::instance().getConfigData().setSectionList(
                "round", "sprt-tournament", {});
        }
    }
}

SprtConfig& SprtTournamentData::sprtConfig() {
    return *sprtConfig_;
}

const SprtConfig& SprtTournamentData::sprtConfig() const {
    return *sprtConfig_;
}

QaplaTester::TournamentResult SprtTournamentData::getTournamentResult() const {
    if (sprtManager_) {
        return sprtManager_->getResult();
    }
    return QaplaTester::TournamentResult{};
}

bool SprtTournamentData::createTournament(bool verbose) {
    try {
        // Build engine configurations with global settings applied
        std::vector<EngineConfig> selectedEngines;
        for (auto& tournamentConfig : engineConfigurations_) {
            if (!tournamentConfig.isSelected()) {
                continue;
            }
            EngineConfig engine = tournamentConfig;

            // Apply global settings to engine
            QaplaTester::EngineGlobalConfigFile::applyGlobalConfig(engine, eachEngineConfig_);
            
            selectedEngines.push_back(engine);
        }
        if (selectedEngines.size() != 2) {
            throw std::runtime_error("SPRT tournament requires exactly 2 engines.");
        }

        // Set up SPRT config with openings
        sprtConfig_->openings = tournamentOpening_->openings();
        if (sprtConfig_->openings.file.empty()) {
            throw std::runtime_error("No openings file specified.");
        }

        // Set PGN output options and create tournament
        if (sprtManager_) {
            PgnSave::tournament().setOptions(tournamentPgn_->pgnOptions());
            poolAccess_->getAdjudicationManager().setDrawAdjudicationConfig(tournamentAdjudication_->drawConfig());
            poolAccess_->getAdjudicationManager().setResignAdjudicationConfig(tournamentAdjudication_->resignConfig());
            sprtManager_->createTournament(selectedEngines, *sprtConfig_);
            
            // Clear Monte Carlo results when creating new tournament
            sprtManager_->clearMonteCarloResult();
        } else {
            throw std::runtime_error("Internal error, SPRT manager not initialized");
        }
    } catch (const std::exception& ex) {
        if (verbose) {
            SnackbarManager::instance().showError(std::string("Failed to create SPRT tournament:\n ") + ex.what());
        }
        return false;
    }
    return true;
}

void SprtTournamentData::loadTournament() {
    if (createTournament(false) && sprtManager_) {
        auto& configData = QaplaConfiguration::Configuration::instance().getConfigData();
        auto sections = configData.getSectionList("round", "sprt-tournament")
            .value_or(std::vector<QaplaHelpers::IniFile::Section>{});
        sprtManager_->setGameResults(sections);
    }
}

bool SprtTournamentData::mayStartTournament(bool verbose) {
    if (!sprtManager_) {
        if (verbose) {
            SnackbarManager::instance().showError("Internal error, SPRT manager not initialized", 
                false, "sprt-tournament");
        }
        return false;
    }

    if (isMonteCarloTestRunning()) {
        if (verbose) {
            SnackbarManager::instance().showNote("Cannot start tournament while Monte Carlo test is running.",
                false, "sprt-tournament");
        }
        return false;
    }

    // Count gauntlet and non-gauntlet engines
    int gauntletCount = 0;
    int nonGauntletCount = 0;
    
    for (const auto& config : engineConfigurations_) {
        if (!config.isSelected()) {
            continue;
        }
        if (config.isGauntlet()) {
            ++gauntletCount;
        } else {
            ++nonGauntletCount;
        }
    }

    // Validate gauntlet configuration
    if (gauntletCount != 1 || nonGauntletCount != 1) {
        if (verbose) {
            if (gauntletCount == 0) {
                SnackbarManager::instance().showError(
                    "SPRT tournament requires exactly one engine marked as gauntlet (engine under test).\n"
                    "Please select the gauntlet checkbox for the engine you want to test.",
                    false, "sprt-tournament");
            } else if (nonGauntletCount == 0) {
                SnackbarManager::instance().showError(
                    "SPRT tournament requires exactly one engine NOT marked as gauntlet (comparison engine).\n"
                    "Please uncheck the gauntlet checkbox for the comparison engine.",
                    false, "sprt-tournament");
            } else {
                SnackbarManager::instance().showError(
                    "SPRT tournament requires exactly one gauntlet engine and one non-gauntlet engine.\n"
                    "Currently selected: " + std::to_string(gauntletCount) + " gauntlet, " +
                    std::to_string(nonGauntletCount) + " non-gauntlet engines.",
                    false, "sprt-tournament");
            }
        }
        return false;
    }


    return true;
}

void SprtTournamentData::startTournament() {
    if (!mayStartTournament(true)) {
        return;
    }
    // An engine that is not there would lose every game by forfeit, see TournamentData.
    std::vector<EngineConfig> selectedEngines;
    for (const auto& config : engineConfigurations_) {
        if (config.isSelected()) {
            selectedEngines.push_back(config);
        }
    }
    if (auto problem = QaplaTester::EngineWorkerFactory::findUnstartableEngine(selectedEngines)) {
        SnackbarManager::instance().showError("SPRT tournament not started: " + *problem,
            false, "sprt-tournament");
        return;
    }
    if (!createTournament(true)) {
        return;
    }
    if (isFinished()) {
        SnackbarManager::instance().showNote("Tournament already finished", 
            false, "sprt-tournament");
    }

    state_ = State::Starting;

    {
        // The user interface may block here, and that is not a fault of its own: it is
        // waiting for engines to stop. Taken out of the frame -- see UiThreadWatch::Waiting.
        UiThreadWatch::Waiting waiting(std::string(UiThreadWatch::POOL_SECTION) + ":sprt-clear-a");
        poolAccess_->clearAll();
    }
    state_ = State::Starting;
    
    sprtManager_->schedule(sprtManager_, imguiConcurrency_->getExternalConcurrency(), *poolAccess_);
    imguiConcurrency_->init();
    imguiConcurrency_->setActive(true);
    state_ = State::Starting;
    SnackbarManager::instance().showSuccess("SPRT tournament started",
        false, "sprt-tournament");
}

void SprtTournamentData::pollData() {
    // Named apart from the other polls so that a frame spent here says which run
    // it was spent on -- the same reason a tool call is timed as "tool:<name>".
    QaplaWindows::UiThreadWatch::Section section("poll:sprt");

    if (sprtManager_) {
        // Each named, for as long as it takes to find out which of them costs the frame. A
        // Section is a timestamp and a string swap; what it measures is worth that.
        { QaplaWindows::UiThreadWatch::Section step("poll:sprt:store"); updateTournamentResults(); }
        { QaplaWindows::UiThreadWatch::Section step("poll:sprt:results"); populateResultTable(); }
        { QaplaWindows::UiThreadWatch::Section step("poll:sprt:sprt"); populateSprtTable(); }
        { QaplaWindows::UiThreadWatch::Section step("poll:sprt:causes"); populateCausesTable(); }
        { QaplaWindows::UiThreadWatch::Section step("poll:sprt:boards"); boardWindowList_.populateViews(); }
        { QaplaWindows::UiThreadWatch::Section step("poll:sprt:montecarlo"); populateMonteCarloTable(); }
        
        // Update state based on running games
        bool anyRunning = boardWindowList_.isAnyRunning();
        if (state_ == State::Starting && anyRunning) {
            state_ = State::Running;
        }
        if (state_ == State::Running && !anyRunning) {
            // Tournament just stopped - check if it finished naturally
            if (isFinished()) {
                auto sprtResult = sprtManager_->computeSprt();
                SnackbarManager::instance().showSuccess("SPRT tournament finished:\n" + sprtResult.info);
            }
            state_ = State::Stopped;
        }
        // Both pending-stop states end the same way: once no game is left running, the test is
        // stopped. Same transition TournamentData::populateRunningTable() makes.
        if ((state_ == State::GracefulStopping || state_ == State::Stopping) && !anyRunning) {
            state_ = State::Stopped;
        }

    }
}

void SprtTournamentData::stopPool(bool graceful) {
    // Must be called before deactivating the control so that the pool is informed about
    // setting concurrency to zero. Uses stop() (not update(0)) so the user's configured
    // concurrency survives the stop -- see ImGuiConcurrency's class doc comment.
    imguiConcurrency_->stop();
    // Prevents that concurrency control tells the pool to start new tasks when calculations are stopped
    imguiConcurrency_->setActive(false);

    auto oldState = state_;
    state_ = graceful ? State::GracefulStopping : State::Stopping;
    if (!graceful) {
        // If we are not graceful, we stop all immediately
        poolAccess_->stopAll();
    }

    // Also stop Monte Carlo test if running
    bool wasMonteCarloRunning = isMonteCarloTestRunning();
    stopMonteCarloTest();

    if (oldState == State::Stopping && !wasMonteCarloRunning) {
        SnackbarManager::instance().showNote("SPRT tournament is already stopping.",
            false, "sprt-tournament");
        return;
    }
    if (oldState == State::Stopped && !wasMonteCarloRunning) {
        // Reset what the assignment above just set: nothing is running, so neither pending-stop
        // state is true. Without this a "stop" on an idle test parked it in GracefulStopping until
        // the next poll() happened to clear it.
        state_ = State::Stopped;
        SnackbarManager::instance().showNote("SPRT tournament is not running.");
        return;
    }
    if (oldState == State::GracefulStopping && graceful && !wasMonteCarloRunning) {
        SnackbarManager::instance().showNote("SPRT tournament is already stopping gracefully.",
            false, "sprt-tournament");
        return;
    }
   
    if (wasMonteCarloRunning) {
        SnackbarManager::instance().showSuccess("Monte Carlo test stopped", false, "sprt-tournament");
    } else {
        SnackbarManager::instance().showSuccess(
            graceful ? 
                "SPRT tournament stopped.\nFinishing ongoing games." : 
                "SPRT tournament stopped",
            false, "sprt-tournament"
        );
    }
}

void SprtTournamentData::clear() {
    const bool hadResults = hasResults();
    std::string message = isRunning() ?
        "SPRT tournament stopped.\nAll SPRT tournament results have been cleared." :
        "All SPRT tournament results have been cleared.";
    imguiConcurrency_->setActive(false);
    // Ends the run before returning, on both paths and like TournamentData::clear() does -- an
    // early "nothing to clear" return used to leave a test that had just been stopped abruptly
    // parked in a pending-stop state until some later frame's pollData() cleared it. clearAll()
    // waits for the games to really be gone, so Stopped is only claimed once it is true.
    {
        // The user interface may block here, and that is not a fault of its own: it is
        // waiting for engines to stop. Taken out of the frame -- see UiThreadWatch::Waiting.
        UiThreadWatch::Waiting waiting(std::string(UiThreadWatch::POOL_SECTION) + ":sprt-clear-b");
        poolAccess_->clearAll();
    }
    state_ = State::Stopped;
    if (!hadResults) {
        SnackbarManager::instance().showNote("Nothing to clear.", false, "sprt-tournament");
        return;
    }
    sprtManager_ = std::make_unique<SprtManager>();

    montecarloTable_.clear();

    SnackbarManager::instance().showSuccess(message, false, "sprt-tournament");
}

void SprtTournamentData::stopPoolAbruptlyAndWait() {
    stopPool(false);
    // Drains the pool instead of waiting for pollData() to notice on some later frame -- that
    // never happens while this call is holding the UI thread anyway.
    {
        // The user interface may block here, and that is not a fault of its own: it is
        // waiting for engines to stop. Taken out of the frame -- see UiThreadWatch::Waiting.
        UiThreadWatch::Waiting waiting(std::string(UiThreadWatch::POOL_SECTION) + ":sprt-wait");
        poolAccess_->waitForTask();
    }
    state_ = State::Stopped;
}

void SprtTournamentData::setPoolConcurrency(uint32_t count, bool nice, bool direct) {
    if (!isRunning()) {
        return;
    }
    imguiConcurrency_->setNiceStop(nice);
    imguiConcurrency_->update(count, direct);
}

uint32_t SprtTournamentData::getExternalConcurrency() const {
    return imguiConcurrency_->getExternalConcurrency();
}

void SprtTournamentData::setExternalConcurrency(uint32_t count) {
    imguiConcurrency_->setExternalConcurrency(count);
}

bool SprtTournamentData::hasResults() const {
    return (sprtManager_ != nullptr && sprtManager_->hasResults());
}

bool SprtTournamentData::isAnyRunning() const {
    return isRunning() || isMonteCarloTestRunning();
}

bool SprtTournamentData::isFinished() const {
    if (!sprtManager_) {
        return false;
    }
    return sprtManager_->isFinished();
}

void SprtTournamentData::activateBoardView([[maybe_unused]] size_t gameIndex) {
    // gameIndex is kept for compatibility with tournament activateBoardView interface
    // Might be required later
    if (!sprtManager_) {
        return;
    }
  
    boardWindowList_.setActiveWindowId("SPRT");
}

void SprtTournamentData::populateResultTable() {
    resultTable_.clear();

    if (!sprtManager_) {
        return;
    }

    auto duelResult = sprtManager_->getDuelResult();

    std::vector<std::string> row;
    row.push_back(duelResult.getEngineA());
    row.push_back(duelResult.getEngineB());
    row.push_back(std::format("{:.1f}%", duelResult.engineARate() * 100.0));
    row.push_back(std::to_string(duelResult.total()));
    resultTable_.push(row);
}

std::string SprtTournamentData::resultsAsText() {
    // Refilled first, because these tables are a render cache: pollData() fills them while a test
    // is running, and nothing does afterwards. Reading them straight would have answered "no
    // results" for a finished test sitting right there on the screen -- the one moment the answer
    // matters most. Both calls are a handful of rows and idempotent.
    populateResultTable();
    populateSprtTable();

    auto sprtText = sprtTable_.toText();
    auto duelText = resultTable_.toText();
    if (sprtText.empty() && duelText.empty()) {
        return {};
    }
    std::string text;
    if (!sprtText.empty()) {
        text += "SPRT test:\n" + sprtText;
    }
    if (!duelText.empty()) {
        if (!text.empty()) {
            text += "\n";
        }
        text += "Duel:\n" + duelText;
    }
    return text;
}

TableContents SprtTournamentData::resultsAsTable() {
    // Refilled first -- see resultsAsText() for why.
    populateResultTable();
    populateSprtTable();

    // The SPRT table is the one a caller means by "the result": the verdict, the LLR, the games
    // played. The duel table beside it is the same games counted as a head-to-head score, and is
    // left to resultsAsText(), which has room for both.
    auto sprtContents = sprtTable_.contents();
    return sprtContents.rows.empty() ? resultTable_.contents() : sprtContents;
}

void SprtTournamentData::drawResultTable(const ImVec2& size) {
    auto duelResult = sprtManager_->getDuelResult();
    if (duelResult.total() == 0) {
        return;
    }
    resultTable_.draw(size, false);
}

void SprtTournamentData::populateSprtTable() {
    sprtTable_.clear();

    if (!sprtManager_) {
        return;
    }

    const auto& allResults = sprtManager_->getSprtResults();
    
    if (allResults.empty()) {
        return;
    }

    auto addSprtRowFromResult = [&](const SprtResult& sprtResult, const std::string& model, 
                                     bool usePenta, bool isDefault = false) {
        std::vector<std::string> row;
        
        std::string modelInfo = model;
        if (usePenta) {
            modelInfo += " (penta)";
        }
        if (isDefault) {
            modelInfo += " [used]";
        }
        row.push_back(modelInfo);
        
        std::string status;
        if (sprtResult.isFinished()) {
            status = "Finished";
        } else if (sprtResult.isRunning()) {
            status = "Running";
        } else {
            status = "Not Started";
        }
        row.push_back(status);
        row.push_back(sprtResult.engineA);
        row.push_back(sprtResult.engineB);
        row.push_back(sprtResult.info);
        
        sprtTable_.push(row);
    };

    for (size_t roundIndex = 0; roundIndex < allResults.size(); ++roundIndex) {
        const auto& resultsForRound = allResults[roundIndex];
        
        if (resultsForRound.empty()) {
            continue;
        }
        
        bool hasEnoughGamesForPenta = (resultsForRound.size() > 3);
        
        auto findResult = [&](const std::string& model, bool usePenta) -> const SprtResult* {
            for (const auto& result : resultsForRound) {
                if (result.model == model && result.pentanomial == usePenta) {
                    return &result;
                }
            }
            return nullptr;
        };

        const SprtResult* configuredResult = findResult(sprtConfig_->model, sprtConfig_->pentanomial);
        if (configuredResult != nullptr) {
            addSprtRowFromResult(*configuredResult, sprtConfig_->model, sprtConfig_->pentanomial, true);
        }
        
        if (showAllSprtModels_) {
            for (const auto& model : {"normalized", "logistic", "bayesian"}) {
                if (model != sprtConfig_->model || sprtConfig_->pentanomial) {
                    const SprtResult* result = findResult(model, false);
                    if (result != nullptr) {
                        addSprtRowFromResult(*result, model, false);
                    }
                }
            }
            
            if (hasEnoughGamesForPenta) {
                for (const auto& model : {"normalized", "logistic"}) {
                    if (model != sprtConfig_->model || !sprtConfig_->pentanomial) {
                        const SprtResult* result = findResult(model, true);
                        if (result != nullptr) {
                            addSprtRowFromResult(*result, model, true);
                        }
                    }
                }
            }
        }
    }
}

void SprtTournamentData::drawSprtTable(const ImVec2& size) {
    auto duelResult = sprtManager_->getDuelResult();
    if (duelResult.total() == 0) {
        return;
    }
    sprtTable_.draw(size, false);
}

void SprtTournamentData::populateCausesTable() {
    if (!sprtManager_) {
        return;
    }

    auto duelResult = sprtManager_->getDuelResult();
    std::vector<EngineDuelResult> duelResults;
    
    // Add result from perspective of engine A
    duelResults.push_back(duelResult);
    
    // Add result from perspective of engine B (switched sides)
    duelResults.push_back(duelResult.switchedSides());
    
    causesTable_.populate(duelResults);
}

void SprtTournamentData::populateMonteCarloTable() {
    if (!sprtManager_) {
        return;
    }

    montecarloTable_.clear();
    
    sprtManager_->withMonteCarloResult([this](const QaplaTester::MonteCarloResult& result) {
        for (const auto& row : result.rows) {
            montecarloTable_.push(std::vector<std::string>{
                std::to_string(row.eloDifference),
                std::format("{:.1f}", row.noDecisionPercent),
                std::format("{:.1f}", row.h0AcceptedPercent),
                std::format("{:.1f}", row.h1AcceptedPercent),
                std::format("{:.1f}", row.avgGames)
            });
        }
    });
}

void SprtTournamentData::drawCauseTable(const ImVec2& size) {
    if (causesTable_.size() == 0) {
        return;
    }
    causesTable_.draw(size);
}

void SprtTournamentData::drawMonteCarloTable(const ImVec2& size) {
    if (montecarloTable_.size() == 0) {
        return;
    }
    montecarloTable_.draw(size);
}

std::string SprtTournamentData::saveTournament(const std::string& filename) {
    if (filename.empty()) {
        SnackbarManager::instance().showError("No filename specified for saving SPRT tournament.",
            false, "sprt-tournament");
        return "no filename was given";
    }

    try {
        // Work on a local copy so that saving cannot alter the app's own persisted
        // settings (configData is also autosaved to qapla-chess-gui.ini).
        //
        // ImGuiEngineSelect::updateConfiguration() keeps the ("engine", "sprt-tournament")
        // section list in sync on every change, but that list is the widget's full state
        // including the deselected engines -- replace it with the participants only.
        // The engines are written as configured: the file carries the "each" section too,
        // so whoever runs it applies those defaults itself.
        //
        // The stored "each" section is the GUI's own, which keeps a switched-off setting's
        // value alongside its "use..." flag -- a distinction a state file does not have.
        // toEachSection() reduces it to the settings actually in force, in the CLI's spelling,
        // and withoutEachDefaults() takes those keys out of the engine sections: read with the
        // CLI's rule, an engine's own entry would otherwise beat the global setting.
        auto saveData = QaplaConfiguration::Configuration::instance().getConfigData();
        const auto each =
            QaplaConfiguration::toEachSection(instance().eachEngineConfig_, "sprt-tournament");
        saveData.setSectionList("engine", "sprt-tournament",
            QaplaConfiguration::withoutEachDefaults(
                QaplaConfiguration::toParticipantSections(
                    instance().engineConfigurations_, "sprt-tournament"), each));
        saveData.setSectionList("each", "sprt-tournament", { each });
        QaplaTester::SprtTournamentFile::save(filename, saveData, "sprt-tournament");

        SnackbarManager::instance().showSuccess("SPRT tournament saved to: " + filename,
            false, "sprt-tournament");
    }
    catch (const std::exception& e) {
        SnackbarManager::instance().showError("Failed to save SPRT tournament: " + std::string(e.what()),
            false, "sprt-tournament");
        return e.what();
    }
    return {};
}

std::string SprtTournamentData::loadTournament(const std::string& filename) {
    if (filename.empty()) {
        SnackbarManager::instance().showError("No filename specified for loading SPRT tournament.",
            false, "sprt-tournament");
        return "no filename was given";
    }

    try {
        auto& configData = QaplaConfiguration::Configuration::instance().getConfigData();
        QaplaConfiguration::loadStateFileSections(filename, configData,
            QaplaTester::SprtTournamentFile::sectionNames, QaplaTester::SprtTournamentFile::id);

        // Reload configuration from the updated singleton
        loadEngineSelectionConfig();
        tournamentOpening_->loadConfiguration();
        tournamentPgn_->loadConfiguration();
        sprtConfiguration_->loadConfiguration();
        loadGlobalSettingsConfig();

        // Create tournament based on the configuration and load the tournament data
        loadTournament();

        SnackbarManager::instance().showSuccess("SPRT tournament loaded from: " + filename,
            false, "sprt-tournament");
    }
    catch (const std::exception& e) {
        SnackbarManager::instance().showError("Failed to load SPRT tournament: " + std::string(e.what()),
            false, "sprt-tournament");
        return e.what();
    }
    return {};
}

bool SprtTournamentData::runMonteCarloTest() {
    if (!sprtManager_) {
        SnackbarManager::instance().showError("Internal error, SPRT manager not initialized",
            false, "sprt-tournament");
        return false;
    }

    SnackbarManager::instance().showNote("Monte Carlo test started.");
    bool started = sprtManager_->runMonteCarloTest(*sprtConfig_);
    
    if (!started) {
        SnackbarManager::instance().showNote("Monte Carlo test is already running.",
            false, "sprt-tournament");
    }
    
    return started;
}

bool SprtTournamentData::isMonteCarloTestRunning() const {
    return sprtManager_ && sprtManager_->isMonteCarloTestRunning();
}

void SprtTournamentData::stopMonteCarloTest() {
    if (sprtManager_) {
        sprtManager_->stopMonteCarloTest();
    }
}
