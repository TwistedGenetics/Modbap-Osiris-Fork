#pragma once

/** What other parts of the UI need from the SD Card page */

#include "cardio.hpp"

/** A slot on the card being laid out */
osiris::Slot *cardSlot(int bank, int slot);
/** Saves the card so the next bulk change can be undone with the page's Undo button */
void cardSnapshot(const char *label);
void cardSetStatus(const std::string &status);
/** Up to `count` free slots, starting at the selected slot and then from A1 */
std::vector<osiris::Position> cardFreeSlots(int count);
/** Sets a bank's pack name if it doesn't have one yet */
void cardSetPackIfEmpty(int bank, const std::string &pack);
/** The card being laid out, for the Generate WavPak window (which changes it only on Commit or Undo) */
osiris::Card *cardGet();
/** Call after changing the card from outside the page */
void cardChanged();

// For the automated GUI run (screenshot mode): the export dialog's destination and existing-folder choice (0 backup,
// 1 merge), the last export's result, and the project save/open paths the file dialogs would give
void cardScriptExportTo(const std::string &dest, int existing);
const osiris::ExportResult &cardLastExport();
bool cardSaveProjectTo(const std::string &path, std::string *error);
bool cardOpenProjectFrom(const std::string &path, std::string *error);

// Audition (OS-022), for the automated audio tests
void cardSelect(int bank, int slot);
/** Why the selected slot can't be played ("Empty slot...", "Invalid waveform data..."), or empty */
std::string cardAuditionProblem();
void cardSetAuditionOnSelect(bool on);
