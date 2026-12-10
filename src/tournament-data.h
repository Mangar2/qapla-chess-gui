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

#pragma once


#include "viewer-board-window.h"
#include "viewer-board-window-list.h"
#include "imgui-table.h"
#include "imgui-causes-table.h"
#include "imgui-engine-select.h"
#include "imgui-engine-global-settings.h"
#include "imgui-tournament-opening.h"
#include "imgui-tournament-pgn.h"
#include "imgui-tournament-adjudication.h"
#include "imgui-tournament-configuration.h"
#include "game-manager-pool-access.h"
#include "callback-manager.h"

#include <base-elements/ini-file.h>
#include <engine-handling/engine-option.h>
#include <engine-handling/engine-config.h>
#include <opening/pgn-io.h>
#include <opening/pgn-save.h>
#include <game-manager/adjudication-manager.h>
#include <base-elements/time-control.h>
#include <base-elements/logger.h>

#include <memory>
#include <optional>
#include <ostream>
#include <string>
#include <unordered_set>

namespace QaplaTester
{
    class Tournament;
    struct TournamentConfig;
}

class ImGuiConcurrency;

namespace QaplaWindows {

    class TournamentResultIncremental;

	class TournamentData {
    public: 
        enum class State {
            Stopped,
            Starting,
            Running,
            GracefulStopping,
            Stopping
        };

        TournamentData();
        ~TournamentData();

        /**
         * @brief Starts the tournament.
         * @param verbose If true, enables snackbar info on success.
         */
        void startTournament(bool verbose = true);

        /**
		 * @brief Polls the Tournament data for new entries.
		 */
        void pollData();

        /**
		 * @brief Clears the current analysis results.
         * @param verbose If true, enables snackbar infos.
		 */
        void clear(bool verbose = true);

        /**
         * @brief Stops all ongoing tasks in the pool.
         * @param graceful If true, stops tasks gracefully, allowing games to finish.
         */
        void stopPool(bool graceful = false);

        /**
         * @brief Gets the target pool concurrency level.
         * @return The target concurrency level.
         */
        uint32_t getExternalConcurrency() const;

        /**
         * @brief Sets the external concurrency value.
         * @param count The new external concurrency value.
         */
        void setExternalConcurrency(uint32_t count);

        /**
         * @brief Aborts the tournament and returns only once it has really stopped.
         *
         * stopPool(false) only *requests* the abort: it returns while the games are still going
         * away, and State::Stopped is reached some frames later. That is fine for a button -- the
         * person sees the games disappear -- but not for a caller that acts on the return value.
         * The AI issues its next call within milliseconds and then finds a tournament that is
         * still stopping, which is where the stop/configure/start retry loops came from.
         *
         * Blocks the caller (and, since tool handlers run there, the UI thread) for as long as the
         * abort takes -- a moment, not a game. Deliberately offered for the abrupt stop only: a
         * graceful stop plays its games to the end and would freeze the GUI for minutes.
         */
        void stopPoolAbruptlyAndWait();

        /**
         * @brief Sets the pool concurrency level.
         * @param count The number of concurrent tasks to allow.
         * @param nice If true, reduces the number of active managers gradually.
         * @param direct If true, applies the change immediately without debouncing.
         */
        void setPoolConcurrency(uint32_t count, bool nice = true, bool direct = false);

        /**
         * @brief Draws the tournament elo table.
         * @param size Size of the table to draw.
         * @return The index of the selected row, or std::nullopt if no row was selected.
		 */
        std::optional<size_t> drawEloTable(const ImVec2& size);

        /**
         * @brief The same standings as plain text, for a caller that cannot see the screen.
         *
         * Read out of the very table drawEloTable() renders, so the two can never disagree about
         * a number. Refreshes it first, hence non-const. Empty while nothing has been played.
         */
        [[nodiscard]] std::string resultsAsText();

        /**
         * @brief The same standings as data, for a caller that cannot see the drawn table.
         */
        [[nodiscard]] TableContents resultsAsTable();

        /**
         * @brief Draws the tournament results matrix table.
         * @param size Size of the table to draw.
         * @return The index of the selected row, or std::nullopt if no row was selected.
         */
        std::optional<size_t> drawMatrixTable(const ImVec2& size);

        /**
         * @brief Draws the table displaying the running tournament pairings.
         * @param size Size of the table to draw.
         * @return The index of the selected row, or std::nullopt if no row was selected.
         */
        std::optional<size_t> drawRunningTable(const ImVec2& size);

        /**
         * @brief Draws the table displaying the causes for game termination.
         * @param size Size of the table to draw.
         */
        void drawCauseTable(const ImVec2& size);

        /**
         * @brief Draws the table displaying adjudication test results.
         * @param size Size of the table to draw.
         */
        void drawAdjudicationTable(const ImVec2& size);

        /**
         * @brief Returns a reference to the tournament configuration.
         * @return A reference to the tournament configuration.
         */
        QaplaTester::TournamentConfig& config();

        /**
         * @brief Sets the engine configurations for the tournament
         * @param configurations Vector with all engine configurations
         */
        void setEngineConfigurations(const std::vector<ImGuiEngineSelect::EngineConfiguration> &configurations);
 
        /**
         * @brief Sets the GameManagerPool instance to use.
         * @param pool Shared pointer to a GameManagerPool instance.
         */
        void setGameManagerPool(const std::shared_ptr<QaplaTester::GameManagerPool>& pool);
        
        /**
         * @brief Returns a reference to the engine selection.
         * @return Reference to the engine selection.
         */
        ImGuiEngineSelect& getEngineSelect() {
            return *engineSelect_;
        }

        /**
         * @brief Returns a const reference to the engine selection.
         * @return Const reference to the engine selection.
         */
        const ImGuiEngineSelect& getEngineSelect() const {
            return *engineSelect_;
        }

        /**
         * @brief Returns a reference to the global engine settings.
         * @return Reference to the global engine settings.
         */
        ImGuiEngineGlobalSettings& getGlobalSettings() {
            return *globalSettings_;
        }

        /**
         * @brief Returns a const reference to the global engine settings.
         * @return Const reference to the global engine settings.
         */
        const ImGuiEngineGlobalSettings& getGlobalSettings() const {
            return *globalSettings_;
        }

        ImGuiTournamentOpening& tournamentOpening() {
            return *tournamentOpening_;
        }

        const ImGuiTournamentOpening& tournamentOpening() const {
            return *tournamentOpening_;
        }

        /**
         * @brief Returns a reference to the tournament configuration UI component.
         * @return Reference to the tournament configuration UI component.
         */
        ImGuiTournamentConfiguration& tournamentConfiguration() {
            return *tournamentConfiguration_;
        }

        /**
         * @brief Returns a const reference to the tournament configuration UI component.
         * @return Const reference to the tournament configuration UI component.
         */
        const ImGuiTournamentConfiguration& tournamentConfiguration() const {
            return *tournamentConfiguration_;
        }

        /**
         * @brief Returns a reference to the PGN output configuration.
         * @return Reference to the PGN output configuration.
         */
        ImGuiTournamentPgn& tournamentPgn() {
            return *tournamentPgn_;
        }

        /**
         * @brief Returns a const reference to the PGN output configuration.
         * @return Const reference to the PGN output configuration.
         */
        const ImGuiTournamentPgn& tournamentPgn() const {
            return *tournamentPgn_;
        }

        const QaplaTester::PgnSave::Options& pgnConfig() const {
            return tournamentPgn_->pgnOptions();
        }

        QaplaTester::PgnSave::Options& pgnConfig() {
            return tournamentPgn_->pgnOptions();
        }

        /**
         * @brief Returns a reference to the adjudication configuration.
         * @return Reference to the adjudication configuration.
         */
        ImGuiTournamentAdjudication& tournamentAdjudication() {
            return *tournamentAdjudication_;
        }

        /**
         * @brief Returns a const reference to the adjudication configuration.
         * @return Const reference to the adjudication configuration.
         */
        const ImGuiTournamentAdjudication& tournamentAdjudication() const {
            return *tournamentAdjudication_;
        }

        const QaplaTester::AdjudicationManager::DrawAdjudicationConfig& drawConfig() const {
            return tournamentAdjudication_->drawConfig();
        }
        QaplaTester::AdjudicationManager::DrawAdjudicationConfig& drawConfig() {
            return tournamentAdjudication_->drawConfig();
        }
        const QaplaTester::AdjudicationManager::ResignAdjudicationConfig& resignConfig() const {
            return tournamentAdjudication_->resignConfig();
        }
        QaplaTester::AdjudicationManager::ResignAdjudicationConfig& resignConfig() {
            return tournamentAdjudication_->resignConfig();
        }

        /**
         * @brief Returns a const reference to the tournament results.
         * @return Const reference to the current tournament results.
         */
        const QaplaTester::TournamentResult& getTournamentResult() const;

        /**
         * @brief Updates the tournament data in the singleton.
         * @details This method creates Section entries for tournament result data
         */
        void updateTournamentResults();
       
        /**
         * @brief Returns a reference to the tournament data singleton.
         * @return A reference to the tournament data singleton.
         */
        static TournamentData& instance() {
            static TournamentData instance;
            return instance;
		}

        /**
         * @brief Returns true if the tournament is currently running.
         * @return True if the tournament is running, false otherwise.
         */
        bool isRunning() const;

        /**
         * @brief Returns true if the tournament is in the starting state.
         * @return True if the tournament is starting, false otherwise.
         */
        bool isStarting() const {
            return state_ == State::Starting;
        }

        /**
         * @brief Returns the current state of the tournament.
         * @return The current state of the tournament.
         */
        State getState() const {
            return state_;
        }

        /**
         * @brief Checks if the tournament data is available and has games left to play.
         * @return True if the tournament data is available and has games left, false otherwise.
         */
        bool isAvailable() const;

        /**
         * @brief Checks if the tournament has started (tasks have been scheduled) no matter if it is running.
         * @return True if the tournament has started, false otherwise.
         */
        bool hasTasksScheduled() const;

        /**
         * @brief Returns the total number of games scheduled in the tournament.
         * @return Total number of games that will be played.
         */
        uint32_t getTotalScheduledGames() const;

        /**
         * @brief Calculates the total number of games based on current configuration.
         * This works even before the tournament is scheduled.
         * @return Total number of games that would be played with current settings.
         */
        uint32_t getTotalGames() const;

        /**
         * @brief Checks if the tournament is finished (all games played).
         * @return True if the tournament is finished, false otherwise.
         */
        bool isFinished() const;

        /**
         * @brief Returns the number of games that have been completed.
         * @return Number of finished games.
         */
        uint32_t getPlayedGames() const;

        /**
         * @brief Saves all tournament data including configuration and results to a file.
         *
         * Reports the outcome as well as showing it: the snackbar is for the person at the window,
         * and a caller that has no window (see QaplaLlm::Actions) would otherwise have no way to
         * tell a written file from a failed write.
         *
         * @param filename The file path to save the tournament data to.
         * @return Why nothing was saved, or an empty string when it was.
         */
        static std::string saveTournament(const std::string& filename);

        /**
         * @brief Loads all tournament data from a file.
         * @param filename The file path to load the tournament data from.
         * @return Why nothing was loaded, or an empty string when it was. See saveTournament().
         */
        std::string loadTournament(const std::string& filename);

        /**
         * @brief The tournament's settings in the form a state file has them.
         *
         * The sections "tournament", "openings", "pgnoutput", "draw", "resign", "each" and
         * "engine", each with the id "tournament", built from what the tournament holds now:
         * the engines are the participants only, "each" holds the global settings in force, and
         * a switched-off adjudication has no section. Read with the CLI's rules this is the same
         * tournament.
         *
         * @return The sections.
         */
        [[nodiscard]] QaplaHelpers::ConfigData settingsSections() const;

        /**
         * @brief Takes settings in the form of a state file into the tournament.
         *
         * Replaces the sections of the named groups the way loading a state file does -- "each"
         * and "engine" are translated into the GUI's layering, see resolveEachDefaults() -- and
         * reloads the tournament's configuration from them. Engines the user deselected stay in
         * the selection list unless the new participants include them. Game results are kept.
         *
         * @param settings The sections, in the form settingsSections() returns them.
         * @param groups The groups to take; the others stay as they are.
         */
        void takeSettingsSections(const QaplaHelpers::ConfigData& settings,
            const std::vector<std::string>& groups);

	private:
  
        /**
         * @brief Creates the tournament.
         * @param verbose If true, verbose error messages will be shown.
         * @return True if the tournament was created successfully, false otherwise.
         */
        bool createTournament(bool verbose);

        /**
         * @brief Checks if the tournament can be started and shows appropriate error messages.
         * @param verbose If true, error messages will be shown via SnackbarManager.
         * @return True if tournament can be started, false otherwise.
         */
        bool mayStartTournament(bool verbose);

        /**
         * @brief Warns the user if a gauntlet-mode tournament is about to
         * start without any engine explicitly marked as gauntlet.
         * @details The tournament itself falls back to using the first
         * selected engine as the gauntlet engine in that case (see
         * QaplaTester::Tournament::partitionGauntletEngines), so this is a
         * non-blocking notice rather than an error.
         */
        void warnIfNoGauntletEngineSet();

        /**
         * @brief Builds a list of selected engines with global settings applied.
         * @return Vector of EngineConfig for all selected engines.
         */
        std::vector<QaplaTester::EngineConfig> getSelectedEngines() const;

        /**
         * @brief Builds the set of names of all currently selected engines.
         * @details Cheaper than getSelectedEngines() as it neither copies the engine
         *          configurations nor applies the global settings - the name is not
         *          affected by them.
         * @return Names of all selected engines.
         */
        std::unordered_set<std::string> getSelectedEngineNames() const;

        /**
        * @brief Creates a tournament and loads it from the current configuration and engine settings.
        * @param verbose If true, reports via SnackbarManager why no tournament could be created
        *        (and hence why stored game results were not restored). Stays false for the
        *        implicit load at startup, where an incomplete configuration is the normal state.
        */
        void loadTournament(bool verbose = false);
        
        /**
         * @brief Loads the tournament configuration from a list of INI file sections.
         * @details This method processes each section and loads the corresponding configuration data
         *          into the tournament data structure.
         */
        void loadConfig();


         /**
         * @brief Loads the tournament openings from configuration.
         * @details This method loads opening settings from the configuration data.
		 */
        void loadOpenings();

        /**
         * @brief Loads the tournament configuration from configuration data.
         * @details This method loads tournament settings from the configuration data.
         */
        void loadTournamentConfig();

        /**
         * @brief Loads the PGN configuration from configuration data.
         */
        void loadPgnConfig();

        /**
         * @brief Loads the engine selection configuration from configuration data.
         */
        void loadEngineSelectionConfig();

        /**
         * @brief Loads the global engine settings configuration from configuration data.
         */
        void loadGlobalSettingsConfig();

        /**
         * @brief Sets up callbacks for engine selection and global settings.
         */
        void setupCallbacks();

        /**
         * @brief Activates the board view for a specific game index.
         * @param gameIndex The index of the game to activate the board view for.
         */
        void activateBoardView(size_t gameIndex);

        /**
         * @brief Restricts the result aggregation to the currently selected engines.
         *
         * Must be called whenever the engine selection changes, so that the result tables stop
         * showing engines the user removed from the tournament.
         */
        void updateResultEngineFilter();

        void populateEloTable();
        void populateMatrixTable();
		void populateRunningTable();

        /**
         * @brief Builds the data rows for the matrix table.
         * Computes all necessary data internally (duelsMap, sbScores) from result_.
         * @param scoredEngines Vector of scored engines sorted by rank.
         * @return The widest pairwise result string for column width calculation.
         */
        std::string buildMatrixTableRows(
            const std::vector<QaplaTester::TournamentResult::Scored>& scoredEngines);
        void populateCauseTable();

        void populateAdjudicationTable();
        void populateResignTest(QaplaTester::AdjudicationManager::TestResults &results);
        void populateDrawTest(QaplaTester::AdjudicationManager::TestResults &results);

        ViewerBoardWindowList boardWindowList_{"Tournament"};

        // The next four types are only forward declared above, so they are filled in
        // the constructor rather than here: an in-class initialiser calling make_unique
        // needs the complete type, and GCC asks for it while reading the header.
        std::unique_ptr<QaplaTester::Tournament> tournament_;
        std::unique_ptr<QaplaTester::TournamentConfig> config_;
        std::unique_ptr<TournamentResultIncremental> result_;
        std::unique_ptr<ImGuiConcurrency> imguiConcurrency_;
        std::unique_ptr<ImGuiEngineSelect> engineSelect_{std::make_unique<ImGuiEngineSelect>()};
        std::unique_ptr<ImGuiEngineGlobalSettings> globalSettings_{std::make_unique<ImGuiEngineGlobalSettings>()};
        std::unique_ptr<ImGuiTournamentOpening> tournamentOpening_{std::make_unique<ImGuiTournamentOpening>()};
        std::unique_ptr<ImGuiTournamentPgn> tournamentPgn_{std::make_unique<ImGuiTournamentPgn>()};
        std::unique_ptr<ImGuiTournamentAdjudication> tournamentAdjudication_{std::make_unique<ImGuiTournamentAdjudication>()};
        std::unique_ptr<ImGuiTournamentConfiguration> tournamentConfiguration_{std::make_unique<ImGuiTournamentConfiguration>()};

        GameManagerPoolAccess poolAccess_;

        /** @brief Receipts of the stops last sent; see stopPoolAbruptlyAndWait(). */
        std::vector<QaplaHelpers::TaskTicketPtr> pendingStopTickets_;
        QaplaTester::EngineGlobalConfig eachEngineConfig_;
        std::vector<ImGuiEngineSelect::EngineConfiguration> engineConfigurations_; 
        std::unique_ptr<Callback::UnregisterHandle> pollCallbackHandle_;
        std::unique_ptr<Callback::UnregisterHandle> messageCallbackHandle_;

		uint32_t runningCount_ = 0; ///< Number of currently running games

        ImGuiTable eloTable_;
        ImGuiTable runningTable_;
        ImGuiCausesTable causesTable_;
        ImGuiTable adjudicationTable_;
        ImGuiTable matrixTable_;

        State state_ = State::Stopped;
        bool loadedTournamentData_ = false;

    };

}
