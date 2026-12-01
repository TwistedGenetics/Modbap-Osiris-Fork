#pragma once

/** Between the app's card (osiris::Card, cardio.hpp) and the WavPak engine's card image (wavpak.hpp). The engine and
its staging never see osiris::Card; the SD Card page converts with these when generating and when committing. */

#include "cardio.hpp"
#include "wavpak.hpp"

pak::CardImage cardImage(const osiris::Card &card);
/** Writes pack names and every slot (names, source, provenance, samples) into `card`; nothing else of it changes */
void applyCardImage(const pak::CardImage &image, osiris::Card &card);
