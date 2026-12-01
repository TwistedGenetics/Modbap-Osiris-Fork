#pragma once

/** The Generate WavPak window (Milestone 5), opened from the SD Card page */

#include "wavpak.hpp"

#include <string>
#include <vector>

void wavpakOpenDialog();
void wavpakRenderDialog();
bool wavpakDialogOpen();
/** The session as text for card projects (empty if the window was never used) */
std::string wavpakSessionText();
/** Restores a session from a project. False, with the reason, if it can't be read; true with a note in `error` if it
was made by another algorithm version. */
bool wavpakLoadSession(const std::string &text, std::string *error);
/** The OSIRIS INTELLIGENCE session (Phase 2) as text for projects, and restoring it (empty text resets it) */
std::string wavpakIntelligenceText();
bool wavpakLoadIntelligence(const std::string &text, std::string *error);

// For the automated GUI run (screenshot mode)
/** 0 the standard window, 1 OSIRIS INTELLIGENCE */
void wavpakSetMode(int mode);
bool wavpakIntelligenceGenerate();
void wavpakIntelligenceAnalyseStaged(int bank);
/** P2-2: sorts the intelligence mode's target bank in the staged card (bsort::Mode) */
bool wavpakIntelligenceSort(int mode, bool allowCoherent);
void wavpakSetFrameBudget(double ms);
bool wavpakRunning();
bool wavpakStaging();
int wavpakUnresolvedCount();
void wavpakSelect(int bank, int slot);
void wavpakFirstUnresolved();
void wavpakOpenSections();
void wavpakSetBankTab(int bank);
/** 0 recipes, 1 diversity, 2 mutation, 3 advanced DSP */
void wavpakScrollToSection(int section);
/** The profile library (automated run): text fields, a path that answers file dialogs, the kind (0 bank, 1 pack) */
void wavpakLibraryScript(const char *name, const char *rename, const char *dialogPath, int kind);
void wavpakLibrarySelect(const char *name);
std::string wavpakLibraryMessage();
std::string wavpakLibraryFolder();
/** The table the window's audition is playing (32 waves), for the audio tests */
std::vector<float> wavpakAuditionTable();

/** The staged card while staging, otherwise the live card (automated run) */
pak::CardImage wavpakStagedImage();
