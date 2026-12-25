# Changelog

All notable changes to this project will be documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.0.0/),
and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [Unreleased]

### Added
- **CLOP shows which parameters matter**: The status table of a tuning run has a column "Relevance" -- relevant, likely relevant, not detectable or too few samples. It tells whether the results depend on a parameter at all, alone or in its interplay with the others; the estimate of a parameter that is not detectable may be random. The tuning itself is unchanged. The column is in the table of the window and in the `/state` answer of the remote control; the status sentence of `get_status` and the chat keep to the estimates.
- **Chess960 in the tournament and SPRT windows**: The Opening section offers "Variant" -- standard or chess960. Until now only the remote control and the AI chat could set it, although the tester plays Chess960 for tournament, SPRT and CLOP. In the chatbot it is among the further options of the opening step.
- **Move notation and one PGN file per round**: The PGN section offers "Move notation" (SAN or LAN, as engines send moves) and "One file per round", which writes `games-round-001.pgn`, `games-round-002.pgn` and so on instead of one file growing over the whole tournament. Both were stored and sent over the remote control already, but could not be set in the window.
- **Backward analysis can skip the opening book**: "Skip the opening book" in the chatbot's time step, and `skip_book` of `configure_backward_analysis`, leave the moves before the first evaluated move unsearched -- the way the tester writes its book moves -- and leave out games without any evaluation.
- **Book evaluation version and positions per run**: The chatbot's limit step of the book evaluation chooses the book version (2, the default, scores the position after each move; 1 the position it is played from) and how many positions one run searches; starting again continues where it stopped.
- **Results of a tournament that is not running, in the chatbot**: The tournament menu offers "Show Results" as soon as the current tournament has played games, and so does the start step after loading one. Until now the result tables (the Elo table and who played whom with wins, draws and losses) could only be opened while the tournament ran or while an unfinished one waited to be continued -- a finished or loaded tournament offered only New, Save and Load.
- **Every tournament setting over the remote control**: `tournament_settings` reads and sets all settings of the classic tournament -- type, games, rounds, repeat, colour swap, openings with order, plies, start, policy and variant, every PGN option, both adjudications including switching them off, the settings for all engines and each engine's own, its options and the score's point of view included. A setting for all engines set this way is in force for every engine, as in the window; the time control is one for all engines there too, so an engine's own is not offered. Its parameters are the ones a tournament state file of qapla-engine-tester holds, taken from that tool's settings definitions, so a setting added there is offered here without a change to the GUI. A call changes only what it names, is refused as a whole if one value is not accepted, and answers with the complete configuration as JSON. Remote only; the chat keeps `configure_tournament`.
- **Analyse a whole PGN file, backwards**: "Backward Analysis" in the chatbot walks through it -- the file to read, which of its games, by which engine, for how long per position, and where the result goes. The games are loaded into the Pgn view, so they are in front of you while you filter them, with the same filter dialog that view has. What the filter lets through is analysed, each game from its last move back to its first, and written to a PGN file of your choosing with append or overwrite. How many games run at once can be changed while the run is going on. From the moment it starts, the analysis works on its own copy of the games and the Pgn view is free again: load the file it is writing and look at the games that are already done while the rest are still being analysed. Each game being recomputed gets a board of its own beside the tournament's and the EPD run's, named after the two who played it and how it ended -- the engine doing the recomputing is the same for all of them -- and every game starts cleared of what an earlier search said about its moves, so a move carrying an evaluation is one this run has been through.
- **The backward analysis over HTTP**: `configure_backward_analysis` sets its engines, the PGN file to read, the time per position, where the analysed games go and how many run at once; `start`, `stop`, `get_status` and `clear_result` take `type="analysis"` like the other runs, `/wait?type=analysis` blocks until it is over, and `/state` reports it beside the tournament, the SPRT test, the EPD run and the tuning. A caller has no Pgn view to filter games in, so this route reads the file whole. The chatbot's own thread now checks first whether a run is already going: if one is, it opens on what that run is doing and the button that stops it, instead of asking again which games to analyse.
- **Analyse a whole game on the board**: "Analyze Game" in the board's More menu recomputes the game on the board, from its last move back to its first, and writes what the engine finds into every move -- evaluation, principal variation, depth, nodes and time. The engines that played the moves stay with them. Walking backwards is what makes the evaluations worth having: the engine keeps what it learned about the later positions and meets each earlier one already knowing how the game continued from it. It runs on the board's own engines, so the engine window, the clock, the move list and the evaluation bars follow the search while it happens; the moves lose their old evaluations when it starts, so what has already been recomputed can be seen at a glance. The first selected engine analyses, a fixed limit per move has to be set, and the entry stays marked -- as does the More button -- until the run is over or stopped.
- **EPD analysis reads at most 10 000 positions**: A larger position file is cut off after its first 10 000 positions, and the snackbar says so. Reading and keeping hundreds of thousands of positions held the window for seconds at every start and at every autosave.

### Fixed
- **The remote control answers while the window is minimized**: A minimized window draws nothing and its frame loop waits for the window system -- and since every tool call is carried out in that loop, each one ran into its timeout until the window was shown again, during a 15 000-game tournament for hours. The loop is now woken whenever a call, a change from another thread or a shutdown request arrives, answers it without drawing, and goes back to sleep. While nothing is asked for, it runs once every 10 seconds, so autosave and `/wait` keep working too; before, a minimized window saved nothing at all.
- **Tournament openings variant and PGN notation are kept**: The GUI wrote the tournament's settings back without the openings variant (Chess960), the PGN move notation and the PGN file per round, so a value set for them was lost with the next change in the window and missing from a saved tournament file.
- **Large EPD files no longer freeze the GUI**: With a position file of 600 000 positions the window stopped answering as soon as an analysis ran -- no row could be clicked, no run stopped. Saving the results, which the GUI does every minute, searched the whole set for every position and never finished; and every position an engine finished copied all results and rebuilt the whole table. Saving and loading are now linear, a finished position updates only its own row, and the macOS frontend copies only the rows that changed. Measured with 594 673 positions: about 20 frames a second while the run goes on, where before not one frame was drawn after the start. A position not analysed yet also stays to be analysed after a restart; it came back marked as done.
- **A tournament against a missing engine is not started**: An engine whose executable was deleted after it was configured lost no game -- every one was scored a draw, and the tournament ran to its end at 50%. The engine that is there now wins them all by forfeit, and a tournament or SPRT test with a selected engine that cannot be started does not start at all: it says which engine and why. The same reason comes back over HTTP and in the AI chat.
- **File dialogs show the files they ask for**: The dialog for opening a PGN showed no files at all -- it was given the extension `pgn` where it expected the pattern `*.pgn`, and matched only a file literally named "pgn". The two dialogs meant different things by the same argument, and nothing said so. Every dialog is now opened by name -- `openPgnFile`, `saveTournamentFile` and so on -- and only those functions know which extensions a kind of file has, so the same kind cannot be spelled differently in two places. Each filter can also be switched off in the dialog: "All files" is offered beside it, because a filter that cannot be escaped hides files rather than finding them.
- **Linux binary starts without an LLVM runtime installed**: The Linux build now uses `libstdc++`, the runtime every distribution ships, and links it into the binary. It no longer needs `libc++` -- neither to build, where a machine carrying only a 32-bit copy failed the link, nor to start, where the released 0.6.0 binary asked for a `libc++.so.1` that was not there.
- **EPD runs no longer end in a crash**: Two unrelated types shared the name `EpdTest`, so the wrong destructor ran on every EPD result and the application aborted on shutdown with `free(): invalid size`.

## [0.6.0] - 2026-08-27

### Added
- **AI chat**: A chat panel that talks to a local LM Studio model and can operate the GUI through it -- installing engines, configuring and running tournaments, SPRT tests, EPD analyses and CLOP tuning. Thinking can be switched off, and the chat can be cleared.
- **Remote control over HTTP**: `--remote-control` offers the same operations to a program instead of a person, secured by a token. `/state` reports what every activity is doing as data, and results can be saved and loaded by path.
- **CLOP parameter tuning**: Engine parameters can be tuned from the GUI, with a live status table beside the run.
- **Syzygy tablebases for all engines at once**: One switch sets path, probe depth, probe limit and the 50-move rule for every engine, the way the global hash setting does.
- **Engine command-line arguments**: An engine can be given arguments in its configuration.
- **Version number**: The GUI carries the version of `qapla-engine-tester` it is built on (0.6.0) and shows it in the window title and in `--help`, so a GUI and a tester that belong together can be told apart from a pair that does not.
- **Command-line options**: `--config-dir` runs the GUI on a configuration directory of its own, `--remote-desktop` adapts it to a remote session, `--help` lists them all.
- **SprtEnginesResult struct**: New data structure to hold trinomial and pentanomial statistics for SPRT testing
- **simulateGamePair method**: Extracts game pair simulation logic for cleaner Monte Carlo code
- **Pentanomial SPRT support**: Added pentanomial statistics collection for paired games (WW, WD, WL, DD, LD, LL counters)
- **Multiple Elo calculation models**: Support for normalized, logistic, and bayesian SPRT models
- **Enhanced SPRT table**: Displays all model/pentanomial variants for comparison
- **Model selection UI**: Added dropdown to select SPRT calculation model (normalized/logistic/bayesian)
- **Pentanomial checkbox**: UI control to enable/disable pentanomial statistics (auto-disabled for bayesian model)

### Changed
- **Tournament and SPRT files**: A run is autosaved as it goes and reports what could not be read back, and a restart continues the tournament in the file rather than starting a new one.
- **Result tables**: The engine filter counts only the games of the engines it shows, and the result text matches what the GUI exports.
- **SPRT ELO configuration**: Changed ELO bounds (eloLower, eloUpper) from integer to float for more precise SPRT testing
- **Monte Carlo simulation**: Rewritten to simulate game pairs (white/black swaps) with full pentanomial statistics support
- **Monte Carlo simulation**: Updated to use float ELO values with step sizes rounded to one decimal place
- **Monte Carlo simulation**: Added white advantage bias (0.05 expected score) to simulate realistic color influence on game outcomes
- **Float input control**: Added new `inputFloat()` control to imgui-controls with default step=0.1 and stepFast=1.0
- **SPRT calculation**: Integrated fastchess SPRT implementation with support for multiple models and pentanomial statistics
- **Tournament persistence**: Pentanomial statistics are now recalculated when loading saved tournaments
- **Monte Carlo test**: Now supports pentanomial statistics when enabled in configuration

### Fixed
- **Drawing the boards waited for the running games**: With many games at once the window could stand still for over a second at a time while it read a game that was writing its record. It now draws such a game one frame later instead of waiting for it.
- **A stop straight after the start could freeze the GUI**: The stop is now waited out properly, so the window keeps drawing and the next run starts on a clean pool.
- **Large scores lost their minus sign**: A score too wide for its column, such as a tablebase loss, is no longer cut off at the front.
- **An EPD analysis that finished within a single frame** reported itself as still starting.
- **A tutorial started by name** reported itself finished before its first step.
- **Engines outlived a crashed session**: They are now taken down with it.
- **Windows**: Output redirected into a pipe stays redirected, so a test runner sees what the GUI prints.

## [0.2.0] - 2025-12-28

- Corrected display of "wins on time"
- Added horizontal scrollbar in the move list
- Fixed clock display to use the actual time control from the PGN file after loading a PGN game, instead of the GUI's configured time control
- Ensured time control consistency: Reset to GUI settings on new game and update engine handlers on position changes to prevent mismatches between displayed and active game time controls.
- Improved engine display consistency: Show PGN-defined engines during move scrolling, but switch to currently configured engines during Play mode to reflect active computation.
- Initial multilingual support: Added language selector (English, Deutsch, Français), i18n subsystem and initial translation files. Translations are partial and still work-in-progress.
- Fixed: Table filter stays consistend when adding new lines now (problem in Game-End-Cause Table filter)
- Fixed: Log information in the engine log view is no longer empty after 1000 log lines. Having only the last 1000 log entries when opening the window is normal. 
- Added clear button for tutorials
- Added lots of tooltips to explain any control
- File filtering: Open file dialogs for tournaments and SPRT now only display files with appropriate extensions
- Improved Game-End-Cause Table: Filtering the table no longer causes the window layout to jump
- Added tooltips to game viewer tabs showing detailed information (Round, Game, Engines or Position/Engine)
- Clicking on an active game in the tournament window now opens the corresponding game tab
- Engine selections are now always open to simplify user experience
- Chatbot, first version to create tournaments
- Windows file dialogs can no longer get to the background
- Proper Sqpr-Tournament is finished detection including a snackbar message notifying it. 

## [0.1.0] - 2025-11-18

- Initial version
