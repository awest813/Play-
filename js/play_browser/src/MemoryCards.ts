// The saves that games make on the memory cards, as the page shows them.

export const CARD_FILE_EXTENSIONS = [".psu", ".max", ".sps", ".xps", ".ps2"];

export type CardSave = {
    // 0 or 1
    card: number,
    // Its name on the card, which the core knows it by: bytes in hexadecimal
    id: string,
    name: string,
    // What the console's menu calls it, or its name if it has no title
    title: string,
    size: number,
};

// What the core says about one, its bytes in hexadecimal
export type CoreCardSave = { card: number, id: string, title: string, size: number };

// The console's text is Shift-JIS. Titles use its wide letters even in
// English: they become the usual ones. Some games write letters that don't exist.
export function decodeCardText(hex: string) {
    const bytes = Uint8Array.from(hex.match(/../g) || [], (byte) => parseInt(byte, 16));
    return new TextDecoder("shift_jis").decode(bytes).normalize("NFKC").replace(/[\s\uFFFD]+/g, " ").trim();
}

export function readCardSave({ card, id, title, size }: CoreCardSave): CardSave {
    const name = decodeCardText(id);
    return { card, id, name, title: decodeCardText(title) || name, size };
}

export function describeSize(size: number) {
    return `${Math.max(1, Math.ceil(size / 1024)).toLocaleString()} KB`;
}

// "Sly 2", "Sly 2 and Okami" or "3 saves"
export function describeSaves(titles: string[]) {
    const different = titles.filter((title, index) => titles.indexOf(title) === index);
    return different.length > 2 ? `${titles.length} saves` : different.join(" and ");
}
