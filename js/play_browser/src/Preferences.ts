import { KeyBindings, defaultKeyBindings, readKeyBindings } from "./input/KeyBindings";

// The page's own preferences. The emulator keeps its settings itself.
export type TouchControls = "auto" | "on" | "off";

export type Preferences = {
    volume: number,
    muted: boolean,
    pauseWhenHidden: boolean,
    touchControls: TouchControls,
    keys: KeyBindings,
};

const STORAGE_KEY = "play.preferences";

export function defaultPreferences(): Preferences {
    return {
        volume: 1,
        muted: false,
        pauseWhenHidden: true,
        touchControls: "auto",
        keys: defaultKeyBindings(),
    };
}

export function loadPreferences(): Preferences {
    const preferences = defaultPreferences();
    let stored: any = null;
    try {
        stored = JSON.parse(window.localStorage.getItem(STORAGE_KEY) || "null");
    } catch {
        // Storage can be off, or hold something else.
    }
    if(!stored || typeof stored !== "object") {
        return preferences;
    }
    if(typeof stored.volume === "number" && stored.volume >= 0 && stored.volume <= 1) {
        preferences.volume = stored.volume;
    }
    if(typeof stored.muted === "boolean") {
        preferences.muted = stored.muted;
    }
    if(typeof stored.pauseWhenHidden === "boolean") {
        preferences.pauseWhenHidden = stored.pauseWhenHidden;
    }
    if(["auto", "on", "off"].indexOf(stored.touchControls) !== -1) {
        preferences.touchControls = stored.touchControls;
    }
    preferences.keys = readKeyBindings(stored.keys);
    return preferences;
}

export function storePreferences(preferences: Preferences) {
    try {
        window.localStorage.setItem(STORAGE_KEY, JSON.stringify(preferences));
    } catch {
        // They last until the page closes.
    }
}
