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
#include <functional>
#include "tournament-data.h"
#include "tournament-result-incremental.h"
#include "tournament-result-view.h"
#include "viewer-board-window.h"
#include "viewer-board-window-list.h"
#include "snackbar.h"
#include "imgui-concurrency.h"
#include "imgui-engine-global-settings.h"
#include "configuration.h"
#include "config-group-loader.h"
#include "tournament-config-sections.h"

#include <base-elements/string-helper.h>

#include <engine-handling/engine-option.h>
#include <engine-handling/engine-worker-factory.h>

#include <tournament/tournament.h>
#include <tournament/tournament-file.h>
#include <game-manager/tournament-result.h>

#include <game-manager/game-manager-pool.h>
#include <opening/pgn-io.h>
#include <opening/pgn-save.h>
#include <game-manager/adjudication-manager.h>
#include "imgui-table.h"

#include <algorithm>
#include <format>



using namespace QaplaTester;

namespace QaplaWindows {

    TournamentData::TournamentData() : 
        tournament_(std::make_unique<QaplaTester::Tournament>()),
        config_(std::make_unique<QaplaTester::TournamentConfig>()),
        result_(std::make_unique<TournamentResultIncremental>()),
        imguiConcurrency_(std::make_unique<ImGuiConcurrency>()),
        eloTable_(
            "TournamentResult",
            ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_ScrollX | ImGuiTableFlags_ScrollY,
            std::vector<ImGuiTable::ColumnDef>{
                { .name = "Name", .flags = ImGuiTableColumnFlags_WidthFixed, .width = 150.0F },
                { .name = "Elo", .flags = ImGuiTableColumnFlags_WidthFixed, .width = 50.0F, .alignRight = true },
                { .name = "Error", .flags = ImGuiTableColumnFlags_WidthFixed, .width = 50.0F, .alignRight = true },
                { .name = "Score", .flags = ImGuiTableColumnFlags_WidthFixed, .width = 100.0F, .alignRight = true },
                { .name = "%", .flags = ImGuiTableColumnFlags_WidthFixed, .width = 50.0F, .alignRight = true },
                { .name = "Total", .flags = ImGuiTableColumnFlags_WidthFixed, .width = 50.0F, .alignRight = true }
            }
        ),
        runningTable_(
            "Running",
            ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_ScrollX | ImGuiTableFlags_ScrollY,
            std::vector<ImGuiTable::ColumnDef>{
                { .name = "White", .flags = ImGuiTableColumnFlags_WidthFixed, .width = 150.0F },
                { .name = "Black", .flags = ImGuiTableColumnFlags_WidthFixed, .width = 150.0F },
                { .name = "Round", .flags = ImGuiTableColumnFlags_WidthFixed, .width = 50.0F },
                { .name = "Game", .flags = ImGuiTableColumnFlags_WidthFixed, .width = 50.0F },
                { .name = "Opening", .flags = ImGuiTableColumnFlags_WidthFixed, .width = 50.0F }
            }
		),
        adjudicationTable_(
            "Adjudication Tests",
            ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_ScrollX | ImGuiTableFlags_ScrollY,
            std::vector<ImGuiTable::ColumnDef>{
                { .name = "Adjudicate", .flags = ImGuiTableColumnFlags_WidthFixed, .width = 80.0F },
                { .name = "Total", .flags = ImGuiTableColumnFlags_WidthFixed, .width = 50.0F, .alignRight = true },
                { .name = "Correct", .flags = ImGuiTableColumnFlags_WidthFixed, .width = 60.0F, .alignRight = true },
                { .name = "Incorrect", .flags = ImGuiTableColumnFlags_WidthFixed, .width = 70.0F, .alignRight = true },
                { .name = "Saveable", .flags = ImGuiTableColumnFlags_WidthFixed, .width = 80.0F, .alignRight = true },
                { .name = "Total Time", .flags = ImGuiTableColumnFlags_WidthFixed, .width = 80.0F, .alignRight = true }
            }
        ),
        matrixTable_(
            "Results Matrix",
            ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_ScrollX | ImGuiTableFlags_ScrollY | ImGuiTableFlags_Borders,
            std::vector<ImGuiTable::ColumnDef>{
                { .name = "Rank", .flags = ImGuiTableColumnFlags_WidthFixed, .width = 50.0F, .alignRight = true },
                { .name = "Engine", .flags = ImGuiTableColumnFlags_WidthFixed, .width = 150.0F },
                { .name = "Score", .flags = ImGuiTableColumnFlags_WidthFixed, .width = 100.0F, .alignRight = true },
                { .name = "%", .flags = ImGuiTableColumnFlags_WidthFixed, .width = 50.0F, .alignRight = true }
            }
        )
    { 
        setGameManagerPool(std::make_shared<GameManagerPool>());
        runningTable_.setClickable(true);
        
        // Set up engine select options
        ImGuiEngineSelect::Options options;
        options.allowGauntletEdit = true;
        options.allowPonderEdit = true;
        options.allowTimeControlEdit = true;
        options.allowTraceLevelEdit = true;
        options.allowRestartOptionEdit = true;
        options.allowMultipleSelection = true;
        engineSelect_->setOptions(options);
        
        tournamentOpening_->setId("tournament");
        tournamentPgn_->setId("tournament");
        tournamentAdjudication_->setId("tournament");
        tournamentConfiguration_->setId("tournament");
        tournamentConfiguration_->setConfig(config_.get());
        matrixTable_.setFont(FontManager::ibmPlexMonoIndex);
        eloTable_.setFont(FontManager::ibmPlexMonoIndex);

        // Set up callbacks
        setupCallbacks();
        
        loadConfig();
        loadTournament();
    }

    TournamentData::~TournamentData() = default;

    void TournamentData::setupCallbacks() {
        // Callback is triggered whenever the user modifies global engine settings in the UI
        // It copies the settings from the UI component into eachEngineConfig_, which is later
        // used in createTournament() to apply these global settings to all selected engines
        globalSettings_->setConfigurationChangedCallback(
            [this](const QaplaTester::EngineGlobalConfig& settings) {
                eachEngineConfig_ = settings;
            }
        );
        
        // Callback is triggered when the user changes time control settings in the UI
        // It copies the time control string into eachEngineConfig_.timeControl for use in createTournament()
        globalSettings_->setTimeControlChangedCallback(
            [this](const ImGuiEngineGlobalSettings::TimeControlSettings& settings) {
                eachEngineConfig_.timeControl = settings.timeControl;
            }
        );

        // Callback is triggered when the user selects/deselects engines in the UI
        // It updates the list of engine configurations that will be used in the tournament
        engineSelect_->setConfigurationChangedCallback(
            [this](const std::vector<ImGuiEngineSelect::EngineConfiguration>& configurations) {
                engineConfigurations_ = configurations;
                updateResultEngineFilter();
            }
        );

        // Poll callback to regularly update tournament data
        pollCallbackHandle_ = StaticCallbacks::poll().registerCallback(
		    [this]() {
    			this->pollData();
		    }
    	);

        // Message callback to handle external messages
        messageCallbackHandle_ = StaticCallbacks::message().registerCallback(
            [this](const std::string& msg) {
                if (msg == "switch_to_tournament_view") {
                    this->activateBoardView(0);
                }
            }
        );
    }

    void TournamentData::setGameManagerPool(const std::shared_ptr<GameManagerPool>& pool) {
        poolAccess_ = GameManagerPoolAccess(pool);
        boardWindowList_.setPoolAccess(poolAccess_);
        imguiConcurrency_->setPoolAccess(poolAccess_);
    }

    void TournamentData::updateTournamentResults() {
        if (tournament_) {
            auto roundSections = tournament_->getSections();
            if (!roundSections.empty()) {
                QaplaConfiguration::Configuration::instance().getConfigData().setSectionList(
                    "round", "tournament", roundSections);
            }
        }
    }

    const QaplaTester::TournamentResult& TournamentData::getTournamentResult() const {
        return result_->getResult();
    }

    void TournamentData::setEngineConfigurations(const std::vector<ImGuiEngineSelect::EngineConfiguration>& configurations) {
        engineConfigurations_ = configurations;
        updateResultEngineFilter();
        if (!loadedTournamentData_) {
            loadedTournamentData_ = true;
            loadTournament();
        }
    }

    void TournamentData::loadTournament(bool verbose)
    {
        // Without a tournament instance the stored [round] sections below can't be
        // matched to any pairing, so game results are silently dropped -- which is why
        // an explicit user-triggered load reports the reason instead of failing quietly.
        if (createTournament(verbose) && tournament_)
        {
            auto& configData = QaplaConfiguration::Configuration::instance().getConfigData();
            auto sections = configData.getSectionList("round", "tournament")
                .value_or(std::vector<QaplaHelpers::IniFile::Section>{});
            tournament_->load(sections);
        }
    }

    std::vector<EngineConfig> TournamentData::getSelectedEngines() const {
        std::vector<EngineConfig> selectedEngines;
        
        for (const auto& tournamentConfig : engineConfigurations_) {
            if (!tournamentConfig.isSelected()) {
                continue;
            }
            auto engine = tournamentConfig;
            QaplaTester::EngineGlobalConfigFile::applyGlobalConfig(engine, eachEngineConfig_);
            
            selectedEngines.push_back(engine);
        }
        
        return selectedEngines;
    }

    std::unordered_set<std::string> TournamentData::getSelectedEngineNames() const {
        std::unordered_set<std::string> selectedNames;

        for (const auto& tournamentConfig : engineConfigurations_) {
            if (tournamentConfig.isSelected()) {
                selectedNames.insert(tournamentConfig.getName());
            }
        }

        return selectedNames;
    }

    void TournamentData::updateResultEngineFilter() {
        if (!result_) {
            return;
        }
        // An empty engine list means the engines are not loaded yet -- that must not hide the
        // results, while an empty selection legitimately leaves the result tables empty.
        if (engineConfigurations_.empty()) {
            result_->setSelectedEngines(std::nullopt);
            return;
        }
        result_->setSelectedEngines(getSelectedEngineNames());
    }

    bool TournamentData::createTournament(bool verbose) {
        try {
            if (engineConfigurations_.empty()) {
                throw std::runtime_error("No engines configured");
            }
            if (!tournament_) {
                throw std::runtime_error("Internal Error, Tournament instance not initialized");
            }
            config_->openings = tournamentOpening_->openings();
            if (config_->openings.file.empty()) {
                throw std::runtime_error("No openings file specified.");
            }

            auto selectedEngines = getSelectedEngines();

            PgnSave::tournament().setOptions(pgnConfig());
            poolAccess_->getAdjudicationManager().setDrawAdjudicationConfig(tournamentAdjudication_->drawConfig());
            poolAccess_->getAdjudicationManager().setResignAdjudicationConfig(tournamentAdjudication_->resignConfig());
            tournament_->createTournament(selectedEngines, *config_);
        } catch (const std::exception& ex) {
            if (verbose) {
                SnackbarManager::instance().showError(std::string("Failed to create tournament: ") + ex.what(),
                    false, "tournament");
            }
            return false;
        }
        return true;
    }

    bool TournamentData::mayStartTournament(bool verbose) {
        if (!tournament_) {
            if (verbose) {
                SnackbarManager::instance().showError("Internal error, tournament not initialized", 
                    false, "tournament");
            }
            return false;
        }
        if (getTotalGames() == 0) {
            if (verbose) {
                if (config_->type == "gauntlet") {
                    SnackbarManager::instance().showError("No games to play in tournament\n"
                        "Did you forget to set at least one engine as gauntlet engine?", 
                        false, "tournament");
                } else {
                    SnackbarManager::instance().showError("No games to play in tournament\n"
                        "You need at least two engines to play a tournament", 
                        false, "tournament");
                }
            }
            return false;
        }
        if (isFinished()) {
            if (verbose) {
                SnackbarManager::instance().showNote("Tournament already finished", 
                    false, "tournament");
            }
            return false;
        }
        return true;
    }

    void TournamentData::warnIfNoGauntletEngineSet() {
        if (config_->type != "gauntlet") {
            return;
        }
        auto selectedEngines = getSelectedEngines();
        bool hasGauntlet = false;
        for (const auto& engine : selectedEngines) {
            if (engine.isGauntlet()) {
                hasGauntlet = true;
                break;
            }
        }
        if (!hasGauntlet && !selectedEngines.empty()) {
            SnackbarManager::instance().showWarning(
                "No engine marked as gauntlet -- using \"" + selectedEngines.front().getName() +
                "\" as the gauntlet engine (it will play against all others).",
                false, "tournament");
        }
    }

    void TournamentData::startTournament(bool verbose) {
        if (!mayStartTournament(verbose)) {
            return;
        }
        // An engine that is not there would lose every game by forfeit, and the run would look
        // like a finished tournament. Checked here and not in mayStartTournament(), so the start
        // button stays enabled and pressing it says why nothing happens.
        if (auto problem = QaplaTester::EngineWorkerFactory::findUnstartableEngine(getSelectedEngines())) {
            if (verbose) {
                SnackbarManager::instance().showError("Tournament not started: " + *problem,
                    false, "tournament");
            }
            return;
        }
        if (verbose) {
            warnIfNoGauntletEngineSet();
        }
        if (!createTournament(true)) {
            return;
        }

        state_ = State::Starting;

        {
            // The user interface may block here, and that is not a fault of its own: it is
            // waiting for engines to stop. Taken out of the frame -- see UiThreadWatch::Waiting.
            UiThreadWatch::Waiting waiting(std::string(UiThreadWatch::POOL_SECTION) + ":tournament-clear-a");
            poolAccess_->clearAll();
        }
        tournament_->scheduleAll(0, false, *poolAccess_);
        eloTable_.clear();
        populateEloTable();
        runningTable_.clear();
        populateRunningTable();
        imguiConcurrency_->init();
        imguiConcurrency_->setActive(true);

        if (verbose) {
            SnackbarManager::instance().showSuccess("Tournament started", 
                false, "tournament");
        }
	}

    TournamentConfig& TournamentData::config() {
        return *config_;
    }

    void TournamentData::populateEloTable() {
        eloTable_.clear();

        for (auto scored : result_->getScoredEngines()) {
            std::vector<std::string> row;
            row.push_back(scored.engineName);
            row.push_back(std::format("{:.1f}", scored.elo));
            if (scored.error <= 0) {
                row.emplace_back("-");
            } else {
                row.push_back("+/- " + std::to_string(scored.error));
            }
            row.push_back(scored.formatScore());
            row.push_back(std::format("{:.1f}", scored.getPercentage()));
            row.push_back(std::format("{:.0F}", scored.total));
            eloTable_.push(row);
		}
    }

    void TournamentData::populateMatrixTable() {
        constexpr size_t fixedColumns = 4; // Rank, Engine, Score, %
        matrixTable_.clear();

        const auto& scoredEngines = result_->getScoredEngines();
        if (scoredEngines.empty()) {
            return;
        }

        // Build rows first to determine widest pairwise result for optimal column sizing.
        // Note: ImGuiTable stores rows independently of column definitions - column count
        // is only enforced during rendering, not during data insertion.
        std::string widestResult = buildMatrixTableRows(scoredEngines);

        size_t totalColumns = fixedColumns + scoredEngines.size() + 1; // +1 for S-B column
        matrixTable_.resizeColumns(totalColumns);
        
        float pairwiseColumnWidth = widestResult.empty()
            ? 80.0F
            : matrixTable_.calculateTextWidth(widestResult, 35.0F);
        
        size_t colIndex = fixedColumns; 
        for (const auto& scored : scoredEngines) {
            std::string abbrev = TournamentResultView::abbreviateEngineName(scored.engineName);
            matrixTable_.setColumnHead(colIndex++, { 
                .name = abbrev, 
                .flags = ImGuiTableColumnFlags_WidthFixed, 
                .width = pairwiseColumnWidth, 
                .alignRight = true 
            });
        }
        
        matrixTable_.setColumnHead(colIndex, { .name = "S-B", .flags = ImGuiTableColumnFlags_WidthFixed, .width = 80.0F, .alignRight = true });
    }

    std::string TournamentData::buildMatrixTableRows(
        const std::vector<QaplaTester::TournamentResult::Scored>& scoredEngines) {
        
        std::vector<std::string> engineNames;
        engineNames.reserve(scoredEngines.size());
        for (const auto& scored : scoredEngines) {
            engineNames.push_back(scored.engineName);
        }
        
        const auto& tournamentResult = result_->getResult();
        auto duelsMap = TournamentResultView::buildDuelsMap(engineNames, tournamentResult);
        
        std::unordered_map<std::string, double> sbScores;
        TournamentResultView::computeSonnebornBerger(scoredEngines, tournamentResult, sbScores);
        
        std::string widestResult;
        size_t maxLength = 0;
        size_t rank = 1;
        
        for (const auto& scored : scoredEngines) {
            std::vector<std::string> row;
            
            row.push_back(std::format("{:02d}", rank));
            row.push_back(scored.engineName);
            row.push_back(scored.formatScore());
            row.push_back(std::format("{:.1f}", scored.getPercentage()));
            
            for (const auto& opponent : engineNames) {
                std::string result = TournamentResultView::formatPairwiseResult(scored.engineName, opponent, duelsMap);
                if (result.length() > maxLength) {
                    maxLength = result.length();
                    widestResult = result;
                }
                row.push_back(result);
            }
            
            row.push_back(std::format("{:.2f}", sbScores.at(scored.engineName)));
            
            matrixTable_.push(row);
            rank++;
        }
        
        return widestResult;
    }

    void TournamentData::populateCauseTable() {
        std::vector<EngineDuelResult> duelResults;
        
        for (const auto& scored : result_->getScoredEngines()) {
            auto aggregate = scored.result.aggregate(scored.engineName);
            duelResults.push_back(aggregate);
        }
        
        causesTable_.populate(duelResults);
    }

    void TournamentData::populateAdjudicationTable() {
        adjudicationTable_.clear();
        
        auto results = poolAccess_->getAdjudicationManager().computeTestResults();

        populateDrawTest(results);
        populateResignTest(results);
    }

    void TournamentData::populateResignTest(QaplaTester::AdjudicationManager::TestResults &results)
    {
        if (results.hasResignTest)
        {
            std::vector<std::string> row;
            for (const auto &entry : results.resignResult)
            {
                if (entry.key == "label" || entry.key == "total" || entry.key == "correct" 
                    || entry.key == "incorrect" || entry.key == "saved" || entry.key == "total_time")
                {
                    row.push_back(entry.value);
                }
            }
            if (!row.empty())
            {
                adjudicationTable_.push(row);
            }
        }
    }

    void TournamentData::populateDrawTest(QaplaTester::AdjudicationManager::TestResults &results)
    {
        if (results.hasDrawTest)
        {
            std::vector<std::string> row;
            for (const auto &entry : results.drawResult)
            {
                if (entry.key == "label" || entry.key == "total" || entry.key == "correct" 
                    || entry.key == "incorrect" || entry.key == "saved" || entry.key == "total_time")
                {
                    row.push_back(entry.value);
                }
            }
            if (!row.empty())
            {
                adjudicationTable_.push(row);
            }
        }
    }

    void TournamentData::populateRunningTable() {
        if (tournament_) {
            // Never waits for a game that is writing its record: this runs on the thread that
            // draws the window, forty times a second, and waiting there cost frames of half a
            // second with sixteen games running. Rows are collected first and only put into the
            // table if every game answered, so a busy game leaves the table a frame old rather
            // than making its row disappear and come back.
            std::vector<std::vector<std::string>> rows;
            uint32_t running = 0;
            const size_t skipped = poolAccess_->tryWithGameRecords(
                [&](const GameRecord& game, [[maybe_unused]] uint32_t gameIndex) {
                    rows.push_back({game.getWhiteEngineName(),
                                    game.getBlackEngineName(),
                                    std::to_string(game.getRound()),
                                    std::to_string(game.getGameInRound()),
                                    std::to_string(game.getOpeningNo())});
                    ++running;
                },
            [&]([[maybe_unused]] uint32_t gameIndex) -> bool {
                return true;
            });
            if (skipped == 0) {
                runningTable_.clear();
                for (auto& row : rows) {
                    runningTable_.push(row);
                }
                runningCount_ = running;
            }
            bool anyRunning = boardWindowList_.isAnyRunning();
            if (state_ == State::Starting && anyRunning) {
                state_ = State::Running;
            }
            if (state_ != State::Starting && state_ != State::Stopped && !anyRunning) {
                state_ = State::Stopped;
                SnackbarManager::instance().showSuccess("Tournament finished.", 
                    false, "tournament");
            }
        }
	}

    void TournamentData::pollData() {
        // Named apart from the other polls so that a frame spent here says which run
        // it was spent on -- the same reason a tool call is timed as "tool:<name>".
        QaplaWindows::UiThreadWatch::Section section("poll:tournament");

        if (tournament_) {
            // Each named while it is being found out where a 248 ms frame went on Windows.
            bool changed = false;
            {
                QaplaWindows::UiThreadWatch::Section step("poll:tournament:results");
                changed = result_->poll(*tournament_, config_->averageElo);
            }
            if (changed) {
                { QaplaWindows::UiThreadWatch::Section step("poll:tournament:store");
                  updateTournamentResults(); }
                { QaplaWindows::UiThreadWatch::Section step("poll:tournament:elo");
                  populateEloTable(); }
                { QaplaWindows::UiThreadWatch::Section step("poll:tournament:causes");
                  populateCauseTable(); }
                { QaplaWindows::UiThreadWatch::Section step("poll:tournament:adjudication");
                  populateAdjudicationTable(); }
                { QaplaWindows::UiThreadWatch::Section step("poll:tournament:matrix");
                  populateMatrixTable(); }
            }
            { QaplaWindows::UiThreadWatch::Section step("poll:tournament:running");
              populateRunningTable(); }
            { QaplaWindows::UiThreadWatch::Section step("poll:tournament:boards");
              boardWindowList_.populateViews(); }
        }
    }

    bool TournamentData::isRunning() const {
        return state_ != State::Stopped;
	}

    bool TournamentData::isAvailable() const {
        return result_ && result_->hasGamesLeft();
    }

    bool TournamentData::hasTasksScheduled() const {
        return tournament_ && tournament_->hasTasksScheduled();
    }

    uint32_t TournamentData::getTotalGames() const {
        if (!config_) {
            return 0;
        }

        std::vector<QaplaTester::EngineConfig> selectedEngines = getSelectedEngines();
        return QaplaTester::Tournament::calculateTotalGames(selectedEngines, *config_);
    }

    bool TournamentData::isFinished() const {
        return getPlayedGames() >= getTotalGames();
    }

    uint32_t TournamentData::getPlayedGames() const {
        if (!tournament_) {
            return 0;
        }
        // Counted per pairing instead of taking the aggregate from result_, because getTotalGames()
        // only covers the selected engines. Games of engines the user removed from the selection
        // must be left out of both numbers, otherwise the tournament looks finished although the
        // remaining engines still have games to play.
        return TournamentResultIncremental::countPlayedGames(*tournament_, getSelectedEngineNames());
    }

    std::optional<size_t> TournamentData::drawEloTable(const ImVec2& size) {
        if (eloTable_.size() == 0) {
            return std::nullopt;
        }
        return eloTable_.draw(size, true);
    }

    std::string TournamentData::resultsAsText() {
        // Refilled first -- see SprtTournamentData::resultsAsText() for why reading the render
        // cache alone answered "no results" for a finished tournament still on screen.
        populateEloTable();
        return eloTable_.toText();
    }

    TableContents TournamentData::resultsAsTable() {
        // Refilled first, for the same reason resultsAsText() does it: these tables are a render
        // cache, and a finished tournament still on screen would otherwise report no results.
        populateEloTable();
        return eloTable_.contents();
    }

    std::optional<size_t> TournamentData::drawMatrixTable(const ImVec2& size) {
        if (matrixTable_.size() == 0) {
            return std::nullopt;
        }
        return matrixTable_.draw(size, true);
    }

    void TournamentData::activateBoardView(size_t gameIndex) {
        if (!tournament_) {
            return;
        }
        const auto& optRow = runningTable_.getRow(gameIndex);
        if (!optRow) {
            return;
        }
        const auto& row = *optRow;
        // Round.Game:WhiteEngine-BlackEngine
        std::string rowId = std::format("{}.{}:{}-{}", row[2], row[3], row[0], row[1]);
        boardWindowList_.setActiveWindowId(rowId);
    }

    std::optional<size_t> TournamentData::drawRunningTable(const ImVec2& size) {
        if (runningTable_.size() == 0) {
            return std::nullopt;
        }
        const auto clickedLine = runningTable_.draw(size, true);
        if (clickedLine) {
            activateBoardView(*clickedLine);
        }
        return clickedLine;
	}

    void TournamentData::drawCauseTable(const ImVec2& size) {
        if (causesTable_.size() == 0) {
            return;
        }
        causesTable_.draw(size);
    }

    void TournamentData::drawAdjudicationTable(const ImVec2& size) {
        if (adjudicationTable_.size() == 0) {
            return;
        }
        adjudicationTable_.draw(size, true);
    }

    void TournamentData::stopPool(bool graceful) {
        // Must be called before deactivating the control so that the pool is informed about
        // setting concurrency to zero. Uses stop() (not update(0)) so the user's configured
        // concurrency survives the stop -- see ImGuiConcurrency's class doc comment.
        imguiConcurrency_->stop();
        // Prevents that concurrency control tells the pool to start new tasks when calculations are stopped
        imguiConcurrency_->setActive(false);

        auto oldState = state_;
        state_ = graceful ? State::GracefulStopping : State::Stopping;
        if (!graceful) {
            // If we are not graceful, we stop all immediately, and remember the receipts: a stop
            // that is merely sent can still be sitting in a manager's queue when the next run
            // starts, and it then tears that one down. stopPoolAbruptlyAndWait() waits on these.
            pendingStopTickets_ = poolAccess_->stopAll();
        }
        if (oldState == State::Stopping) {
            SnackbarManager::instance().showNote("Tournament is already stopping.", 
                false, "tournament");
            return;
        }
        if (oldState == State::Stopped) {
            state_ = State::Stopped;
            SnackbarManager::instance().showNote("Tournament is not running.", 
                false, "tournament");
            return;
        }
        if (oldState == State::GracefulStopping && graceful) {
            SnackbarManager::instance().showNote("Tournament is already stopping gracefully.", 
                false, "tournament");
            return;
        }
       
        SnackbarManager::instance().showSuccess(
            graceful ? 
                "Tournament stopped.\nFinishing ongoing games." : 
                "Tournament stopped", 
            false, "tournament"
        );
    }

    void TournamentData::clear(bool verbose) {
        if (!hasTasksScheduled()) {
            if (verbose) {
                SnackbarManager::instance().showNote("Nothing to clear.", 
                    false, "tournament");
            }
            return;
        }
        imguiConcurrency_->setActive(false);
        {
            // The user interface may block here, and that is not a fault of its own: it is
            // waiting for engines to stop. Taken out of the frame -- see UiThreadWatch::Waiting.
            UiThreadWatch::Waiting waiting(std::string(UiThreadWatch::POOL_SECTION) + ":tournament-clear-b");
            poolAccess_->clearAll();
        }
        tournament_ = std::make_unique<Tournament>();
        result_ = std::make_unique<TournamentResultIncremental>();
        updateResultEngineFilter();
        if (state_ == State::Running) {
            if (verbose) {
                SnackbarManager::instance().showSuccess("Tournament stopped.\nAll results have been cleared.", 
                    false, "tournament");
            }
        } else {
            if (verbose) {
                SnackbarManager::instance().showNote("All results have been cleared.", 
                    false, "tournament");
            }
        }
        state_ = State::Stopped;
    }

    uint32_t TournamentData::getExternalConcurrency() const {
        return imguiConcurrency_->getExternalConcurrency();
    }

    void TournamentData::setExternalConcurrency(uint32_t count) {
        imguiConcurrency_->setExternalConcurrency(count);
    }

    void TournamentData::stopPoolAbruptlyAndWait() {
        stopPool(false);
        // Every stop this just sent has left its manager's queue before we go on. Without it,
        // "the pool has no work" was answered by a manager that was already idle while our stop
        // was still queued for it.
        {
            // The user interface may block here, and that is not a fault of its own: it is
            // waiting for engines to stop. Taken out of the frame -- see UiThreadWatch::Waiting.
            UiThreadWatch::Waiting waiting(std::string(UiThreadWatch::POOL_SECTION) + ":tournament-stops");
            QaplaTester::GameManagerPool::waitForStops(pendingStopTickets_);
        }
        pendingStopTickets_.clear();
        // Drains the pool instead of waiting for populateRunningTable() to notice on some later
        // frame -- that never happens while this call is holding the UI thread anyway.
        {
            // The user interface may block here, and that is not a fault of its own: it is
            // waiting for engines to stop. Taken out of the frame -- see UiThreadWatch::Waiting.
            UiThreadWatch::Waiting waiting(std::string(UiThreadWatch::POOL_SECTION) + ":tournament-wait");
            poolAccess_->waitForTask();
        }
        state_ = State::Stopped;
    }

    void TournamentData::setPoolConcurrency(uint32_t count, bool nice, bool direct) {
        if (!isRunning()) {
            return;
        }
        imguiConcurrency_->update(count, direct);
        imguiConcurrency_->setNiceStop(nice);
    }

    void TournamentData::loadTournamentConfig() {
        tournamentConfiguration_->loadConfiguration();
    }

    void TournamentData::loadOpenings() {
        tournamentOpening_->loadConfiguration();
        config_->openings = tournamentOpening_->openings();
    }

    void TournamentData::loadPgnConfig() {
        tournamentPgn_->loadConfiguration();
    }

     void TournamentData::loadEngineSelectionConfig() {
        auto sections = QaplaConfiguration::Configuration::instance()
            .getConfigData().getSectionList("engine", "tournament")
            .value_or(std::vector<QaplaHelpers::IniFile::Section>{});
        engineSelect_->setId("tournament");
        engineSelect_->setEnginesConfiguration(sections);
    }

    void TournamentData::loadGlobalSettingsConfig() {
        auto& config = QaplaConfiguration::Configuration::instance();
        
        // Load time control settings first: a state file has no timecontroloptions section and
        // carries its time control in "each" instead, so that one has to be applied last to win
        // over the time control left over from the previously loaded tournament.
        auto timeControlSections = config.getConfigData().getSectionList("timecontroloptions", "tournament")
            .value_or(std::vector<QaplaHelpers::IniFile::Section>{});
        globalSettings_->setId("tournament");
        globalSettings_->setTimeControlConfiguration(timeControlSections);

        // Load global engine settings
        auto globalSections = config.getConfigData().getSectionList("each", "tournament")
            .value_or(std::vector<QaplaHelpers::IniFile::Section>{});
        globalSettings_->setGlobalConfiguration(globalSections);
    }

    namespace {
        // Each tournament config component is loaded independently: if one component's
        // stored data no longer matches its schema, that component falls back to its
        // defaults (with a visible warning) instead of aborting the whole sequence and
        // silently leaving every later component (engines, results, ...) unloaded too.
        void loadConfigStep(const std::string& stepName, const std::function<void()>& step) {
            try {
                step();
            } catch (const std::exception& e) {
                SnackbarManager::instance().showWarning(
                    "Failed to load " + stepName + " configuration, using defaults: " + e.what(),
                    false, "tournament");
            }
        }
    }

    void TournamentData::loadConfig() {
        loadConfigStep("tournament", [this] { loadTournamentConfig(); });
        loadConfigStep("opening", [this] { loadOpenings(); });
        loadConfigStep("PGN output", [this] { loadPgnConfig(); });
        loadConfigStep("adjudication", [this] { tournamentAdjudication_->loadConfiguration(); });
        loadConfigStep("engine selection", [this] { loadEngineSelectionConfig(); });
        loadConfigStep("global engine settings", [this] { loadGlobalSettingsConfig(); });
    }

    std::string TournamentData::saveTournament(const std::string& filename) {
        if (filename.empty()) {
            SnackbarManager::instance().showError("No filename specified for saving tournament.",
                false, "tournament");
            return "no filename was given";
        }

        try {
            // Work on a local copy so that saving cannot alter the app's own persisted
            // settings (configData is also autosaved to qapla-chess-gui.ini).
            //
            // ImGuiEngineSelect::updateConfiguration() keeps the ("engine", "tournament")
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
                QaplaConfiguration::toEachSection(instance().eachEngineConfig_, "tournament");
            saveData.setSectionList("engine", "tournament",
                QaplaConfiguration::withoutEachDefaults(
                    QaplaConfiguration::toParticipantSections(
                        instance().engineConfigurations_, "tournament"), each));
            saveData.setSectionList("each", "tournament", { each });
            QaplaTester::TournamentFile::save(filename, saveData, "tournament");

            SnackbarManager::instance().showSuccess("Tournament saved to: " + filename,
                false, "tournament");
        }
        catch (const std::exception& e) {
            SnackbarManager::instance().showError("Failed to save tournament: " + std::string(e.what()),
                false, "tournament");
            return e.what();
        }
        return {};
    }

    std::string TournamentData::loadTournament(const std::string& filename) {
        if (filename.empty()) {
            SnackbarManager::instance().showError("No filename specified for loading tournament.",
                false, "tournament");
            return "no filename was given";
        }

        try {
            auto& configData = QaplaConfiguration::Configuration::instance().getConfigData();
            QaplaConfiguration::loadStateFileSections(filename, configData,
                QaplaTester::TournamentFile::sectionNames, QaplaTester::TournamentFile::id);

            // Reload configuration from the updated singleton
            loadConfig();

            // Create tournament based on the configuration and load the tournament data
            loadTournament(true);

            SnackbarManager::instance().showSuccess("Tournament loaded from: " + filename,
                false, "tournament");
        }
        catch (const std::exception& e) {
            SnackbarManager::instance().showError("Failed to load tournament: " + std::string(e.what()),
                false, "tournament");
            return e.what();
        }
        return {};
    }

    QaplaHelpers::ConfigData TournamentData::settingsSections() const {
        const std::string id = QaplaTester::TournamentFile::id;
        QaplaHelpers::ConfigData settings;
        settings.setSectionList("tournament", id, tournamentConfiguration_->getSections());
        settings.setSectionList("openings", id, tournamentOpening_->getSections());
        settings.setSectionList("pgnoutput", id, tournamentPgn_->getSections());

        // A switched-off adjudication has no section, the same as the window stores it.
        QaplaHelpers::IniFile::SectionList draw;
        if (drawConfig().active) {
            draw.push_back(QaplaConfiguration::toDrawAdjudicationSection(drawConfig(), id));
        }
        settings.setSectionList("draw", id, draw);
        QaplaHelpers::IniFile::SectionList resign;
        if (resignConfig().active) {
            resign.push_back(QaplaConfiguration::toResignAdjudicationSection(resignConfig(), id));
        }
        settings.setSectionList("resign", id, resign);

        // The same translation saveTournament() makes: the global settings in force, and the
        // participants without the keys those settings already set.
        const auto each = QaplaConfiguration::toEachSection(eachEngineConfig_, id);
        settings.setSectionList("each", id, { each });
        settings.setSectionList("engine", id, QaplaConfiguration::withoutEachDefaults(
            QaplaConfiguration::toParticipantSections(engineConfigurations_, id), each));
        return settings;
    }

    void TournamentData::takeSettingsSections(const QaplaHelpers::ConfigData& settings,
        const std::vector<std::string>& groups) {
        const std::string id = QaplaTester::TournamentFile::id;
        const auto takes = [&](const std::string& group) {
            return std::ranges::find(groups, group) != groups.end();
        };
        const auto sectionsOf = [&](const std::string& group) {
            return settings.getSectionList(group, id).value_or(QaplaHelpers::IniFile::SectionList{});
        };

        auto& configData = QaplaConfiguration::Configuration::instance().getConfigData();
        for (const auto* group : { "tournament", "openings", "pgnoutput", "draw", "resign" }) {
            if (takes(group)) {
                configData.setSectionList(group, id, sectionsOf(group));
            }
        }

        if (takes("each") || takes("engine")) {
            QaplaHelpers::IniFile::Section each{ .name = "each", .entries = {} };
            each.addEntry("id", id);
            if (const auto eachSections = sectionsOf("each"); !eachSections.empty()) {
                each = eachSections.front();
            }
            auto resolved = QaplaConfiguration::resolveEachDefaults(each, sectionsOf("engine"));

            // The selection list also remembers the engines the user switched off, with their
            // settings. A state file has no room for them; they are kept unless they now play.
            std::unordered_set<std::string> participants;
            for (const auto& engine : resolved.engines) {
                participants.insert(engine.getValue("name").value_or(""));
            }
            for (const auto& engine : configData.getSectionList("engine", id)
                    .value_or(QaplaHelpers::IniFile::SectionList{})) {
                if (engine.getValue("selected") == "false"
                    && !participants.contains(engine.getValue("name").value_or(""))) {
                    resolved.engines.push_back(engine);
                }
            }
            configData.setSectionList("each", id, { std::move(resolved.each) });
            configData.setSectionList("engine", id, std::move(resolved.engines));
        }

        loadConfig();
    }

}

