#include "wavpak_card.hpp"

pak::CardImage cardImage(const osiris::Card &card) {
	pak::CardImage image;
	for (int b = 0; b < pak::BANKS; b++) {
		image.pack[b] = card.pack[b];
		for (int s = 0; s < pak::SLOTS; s++) {
			const osiris::Slot &from = card.slots[b][s];
			pak::CardSlot &to = image.slots[b][s];
			to.filled = from.filled;
			to.name = from.name;
			to.source = from.source;
			to.provenance = from.provenance;
			to.waveCount = from.waveCount;
			to.samples = from.samples;
		}
	}
	return image;
}

void applyCardImage(const pak::CardImage &image, osiris::Card &card) {
	for (int b = 0; b < pak::BANKS; b++) {
		card.pack[b] = image.pack[b];
		for (int s = 0; s < pak::SLOTS; s++) {
			const pak::CardSlot &from = image.slots[b][s];
			osiris::Slot &to = card.slots[b][s];
			to.filled = from.filled;
			to.name = from.name;
			to.source = from.source;
			to.provenance = from.provenance;
			to.waveCount = from.waveCount;
			to.samples = from.samples;
		}
	}
}
