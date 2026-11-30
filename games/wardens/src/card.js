// A level-up card: what it does, its name, its icon (an index into assets/ui/icons.png, as
// icons.txt names them) and its line of text.
import { Assets } from "./assets.js";

const GEAR_TEXT = [
    "+10 max health", "+10% armor: less damage taken", "+0.5 meters a second", "+1 meter to the gem pull",
];

export class Card {
    static KIND_SHARPER = 0;
    static KIND_QUICK = 1;
    static KIND_REACH = 2;
    static KIND_GUN = 3;
    static KIND_BULLETS = 4;
    static KIND_GEAR = 5;

    slot = -1;
    outfit = -1;

    constructor(kind, name, icon, text) {
        this.kind = kind;
        this.name = name;
        this.icon = icon;
        this.text = text;
    }

    /** A gear card: `outfit`'s part in `slot`, "Witch Head", its icon the outfit's portrait. */
    static gear(slot, outfit) {
        const card = new Card(Card.KIND_GEAR, Assets.partName(outfit, slot), 5 + outfit, GEAR_TEXT[slot]);
        card.slot = slot;
        card.outfit = outfit;
        return card;
    }
}

Card.SHARPER = new Card(Card.KIND_SHARPER, "Sharper blade", 0, "Sword damage +5");
Card.QUICK = new Card(Card.KIND_QUICK, "Quick hands", 1, "Every weapon's time between attacks -15%");
Card.REACH = new Card(Card.KIND_REACH, "Long reach", 2, "The sword's reach +0.5 meters");
Card.GUN = new Card(Card.KIND_GUN, "Gun", 3, "Adds the gun: it fires at the nearest enemy in front");
Card.BULLETS = new Card(Card.KIND_BULLETS, "More bullets", 4, "The gun fires one more shot at the next nearest enemy");
