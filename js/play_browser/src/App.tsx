import './App.css';
import { CSSProperties, ReactNode, useCallback, useEffect, useLayoutEffect, useRef, useState } from 'react';
import { PlayModule, isSoundBlocked, resumeSound } from './PlayModule';
import {
  bootFile, fileExtension, importCardFile, importStateFile, installPossible, lastSavePicture, loadState, queryStates, restartGame, saveState,
  setPaused,
  showMessage, showWarning, useAppDispatch, useAppSelector,
} from "./Actions";
import { RecentGame, canKeepGames, forgetGame, openGame, recentGames, rememberGame, setGamePicture } from './Library';
import { CARD_FILE_EXTENSIONS } from './MemoryCards';
import { install, startNewVersion } from './Offline';
import { Preferences, loadPreferences, storePreferences } from './Preferences';
import { Keyboard, isForPage } from './input/Keyboard';
import { findAction } from './input/KeyBindings';
import { connectedGamepads, gamepadName, pollGamepads } from './input/Gamepads';
import { PadInput } from './input/PadInput';
import { ControlsPanel } from './components/ControlsPanel';
import { FileButton } from './components/FileButton';
import { GAME_EXTENSIONS, Home } from './components/Home';
import { Icon, IconName, Logo } from './components/Icon';
import { Question, QuestionText } from './components/Question';
import { SavesPanel } from './components/SavesPanel';
import { SettingsPanel } from './components/SettingsPanel';
import { TouchPad } from './components/TouchPad';

type PanelName = "saves" | "settings" | "controls";

const PANELS: { name: PanelName, label: string, icon: IconName }[] = [
  { name: "saves", label: "Saves", icon: "saves" },
  { name: "settings", label: "Settings", icon: "settings" },
  { name: "controls", label: "Controls", icon: "controls" },
];

const MESSAGE_MS = 4000;
const WARNING_MS = 10000;
const IDLE_MS = 2500;
// More pixels than this cost time and can't be told apart.
const MAX_PICTURE_SIZE = 2560;

function focusCanvas() {
  document.getElementById("outputCanvas")?.focus({ preventScroll: true });
}

// The machine's speed, from the pictures it showed in the last second
function Stats({ paused }: { paused: boolean }) {
  const [fps, setFps] = useState<number | null>(null);
  useEffect(() => {
    let last = performance.now();
    const timer = window.setInterval(() => {
      if(PlayModule) {
        // Browsers call a busy page's timers late.
        const now = performance.now();
        setFps(Math.round(PlayModule.getFrames() * 1000 / Math.max(1, now - last)));
        last = now;
        PlayModule.clearStats();
      }
    }, 1000);
    return () => window.clearInterval(timer);
  }, []);
  return <span className="stats" title="Pictures per second">{fps === null || paused ? "– f/s" : `${fps} f/s`}</span>;
}

type ToolProps = {
  label: string,
  icon: IconName,
  shortcut?: string,
  pressed?: boolean,
  disabled?: boolean,
  className?: string,
  onClick: () => void,
  children?: ReactNode,
};

function Tool({ label, icon, shortcut, pressed, disabled, className, onClick, children }: ToolProps) {
  return (
    <button
      type="button"
      className={`tool ${className || ""}`}
      aria-label={label}
      aria-pressed={pressed}
      title={shortcut ? `${label} (${shortcut})` : label}
      disabled={disabled}
      onClick={onClick}
    >
      <Icon name={icon} />
      {children}
    </button>
  );
}

function usePreferences(): [Preferences, (change: Partial<Preferences>) => void] {
  const [preferences, setPreferences] = useState(loadPreferences);
  const change = useCallback((changes: Partial<Preferences>) => {
    setPreferences((previous) => ({ ...previous, ...changes }));
  }, []);
  useEffect(() => storePreferences(preferences), [preferences]);
  return [preferences, change];
}

function useGamepadNames(onConnect: (name: string) => void) {
  const [names, setNames] = useState<string[]>([]);
  useEffect(() => {
    const update = () => setNames(connectedGamepads().map(gamepadName));
    const onConnected = (event: Event) => {
      update();
      onConnect(gamepadName((event as GamepadEvent).gamepad));
    };
    update();
    window.addEventListener("gamepadconnected", onConnected);
    window.addEventListener("gamepaddisconnected", update);
    return () => {
      window.removeEventListener("gamepadconnected", onConnected);
      window.removeEventListener("gamepaddisconnected", update);
    };
  }, [onConnect]);
  return names;
}

function App() {
  const state = useAppSelector((playState) => playState.play);
  const dispatch = useAppDispatch();
  const [preferences, changePreferences] = usePreferences();
  const [games, setGames] = useState<RecentGame[]>([]);
  const [panel, setPanel] = useState<PanelName | null>(null);
  const [dragging, setDragging] = useState(false);
  const [fullscreen, setFullscreen] = useState(false);
  const [idle, setIdle] = useState(false);
  const [messageShown, setMessageShown] = useState(false);
  // On the start page while a game waits
  const [away, setAway] = useState(false);
  const [question, setQuestion] = useState<(QuestionText & { answer: (goOn: boolean) => void }) | null>(null);
  const stage = useRef<HTMLDivElement>(null);
  const picture = useRef<HTMLDivElement>(null);
  // The running game's entry in the list, if it has one
  const gameEntry = useRef("");

  const [pad] = useState(() => new PadInput((button, value) => PlayModule?.setPadInput(button, value)));
  const [keyboard] = useState(() => new Keyboard(pad, preferences.keys));
  keyboard.bindings = preferences.keys;

  const running = state.status === "running";
  const playing = (running && !away) || state.status === "booting";
  // Whether keys and controllers are for the game
  const inGame = running && !away && !question;
  const canOpen = state.moduleReady && state.status !== "booting" && !state.stateBusy;
  const currentSlot = state.slots[state.currentSlot];
  const canSave = running && !state.stateBusy && currentSlot !== undefined;
  const canLoad = canSave && currentSlot.exists && currentSlot.problem === "";

  const gamepads = useGamepadNames(useCallback((name: string) => {
    dispatch(showMessage(`${name} connected.`));
  }, [dispatch]));

  const updateGames = useCallback(() => {
    recentGames().then(setGames, () => setGames([]));
  }, []);
  useEffect(updateGames, [updateGames]);

  // Opening things

  const boot = async (file: File, handle: any) => {
    const result = await dispatch(bootFile(file));
    if(!bootFile.fulfilled.match(result)) {
      return;
    }
    gameEntry.current = "";
    focusCanvas();
    if(handle && canKeepGames()) {
      try {
        gameEntry.current = await rememberGame(file.name, handle);
        updateGames();
      } catch {
        // It only isn't in the list.
      }
    }
  };

  // Stops the game until there's an answer. "Yes" ends it, unless goesOn is set.
  const ask = (text: QuestionText, onYes: () => void, goesOn = false) => {
    const wasPaused = state.paused || !running;
    if(!wasPaused) {
      setPaused(true);
    }
    setQuestion({
      ...text,
      answer: (goOn) => {
        setQuestion(null);
        if(goOn) {
          onYes();
        }
        if((!goOn || goesOn) && !wasPaused) {
          setPaused(false);
        }
        focusCanvas();
      },
    });
  };

  const importCard = async (file: File, card: number) => {
    const result = await dispatch(importCardFile({ file, card, replace: false }));
    if(importCardFile.fulfilled.match(result) && !result.payload.imported) {
      ask({
        title: `Replace ${result.payload.saves}?`,
        text: `It's on memory card ${card + 1} already. What's there now is lost, unless you download it first.`,
        action: "Replace it",
        cancel: "Keep it",
      }, () => dispatch(importCardFile({ file, card, replace: true })), true);
    }
  };

  const openFile = (file: File, handle: any = null) => {
    if(!canOpen || question) {
      return;
    }
    const extension = fileExtension(file.name);
    if(CARD_FILE_EXTENSIONS.indexOf(extension) !== -1) {
      importCard(file, 0);
      return;
    }
    // A save opened during a game loads into it.
    if(extension === ".zip" && running) {
      setAway(false);
      dispatch(importStateFile({ file, slot: state.currentSlot }));
      return;
    }
    const start = () => {
      setAway(false);
      boot(file, handle);
    };
    // Files that can't be opened don't stop the game.
    if(running && GAME_EXTENSIONS.indexOf(extension) !== -1) {
      ask({
        title: `Open ${file.name}?`,
        text: `What you haven't saved in ${state.fileName} is lost.`,
        action: "Open it",
      }, start);
      return;
    }
    boot(file, handle);
  };

  const goToStart = () => {
    setPaused(true);
    // An older warning isn't about the start page. This one isn't shown.
    dispatch(showMessage("Running."));
    if(document.fullscreenElement) {
      document.exitFullscreen().catch(() => {});
    }
    setPanel(null);
    setAway(true);
  };

  const goToGame = () => {
    setAway(false);
    setPaused(false);
    window.setTimeout(focusCanvas, 0);
  };

  const pickFile = canKeepGames() ? async () => {
    let handle: any;
    try {
      [handle] = await (window as any).showOpenFilePicker({
        types: [{ description: "PlayStation 2 games", accept: { "application/octet-stream": GAME_EXTENSIONS } }],
      });
    } catch {
      return; // Nothing was chosen.
    }
    try {
      openFile(await handle.getFile(), handle);
    } catch {
      dispatch(showWarning("Could not read that file."));
    }
  } : undefined;

  const openRecent = async (game: RecentGame) => {
    try {
      openFile(await openGame(game), game.handle);
    } catch(error) {
      dispatch(showWarning(error instanceof Error ? error.message : "Could not read that file."));
    }
  };

  const update = async () => {
    if(!await startNewVersion()) {
      dispatch(showWarning("Play is open in another tab or window. Close it there first."));
    }
  };

  const forget = async (game: RecentGame) => {
    await forgetGame(game.id).catch(() => {});
    updateGames();
  };

  const restart = () => ask({
    title: "Start the game over?",
    text: "What you haven't saved is lost.",
    action: "Start over",
  }, () => dispatch(restartGame()));

  // Files can be dropped anywhere: the browser would leave the page otherwise.
  const openFileNow = useRef(openFile);
  openFileNow.current = openFile;
  useEffect(() => {
    let depth = 0;
    const hasFiles = (event: DragEvent) => !event.dataTransfer?.types || Array.from(event.dataTransfer.types).indexOf("Files") !== -1;
    const onEnter = (event: DragEvent) => {
      if(hasFiles(event)) {
        event.preventDefault();
        depth++;
        setDragging(true);
      }
    };
    const onOver = (event: DragEvent) => {
      if(hasFiles(event)) {
        event.preventDefault();
      }
    };
    const onLeave = () => {
      depth = Math.max(0, depth - 1);
      if(depth === 0) {
        setDragging(false);
      }
    };
    const onDrop = async (event: DragEvent) => {
      depth = 0;
      setDragging(false);
      if(!hasFiles(event)) {
        return;
      }
      event.preventDefault();
      const file = event.dataTransfer?.files[0];
      if(!file) {
        return;
      }
      // Has to be asked for before this function first waits.
      const item: any = event.dataTransfer?.items?.[0];
      const handle = item && typeof item.getAsFileSystemHandle === "function"
        ? await item.getAsFileSystemHandle().catch(() => null)
        : null;
      openFileNow.current(file, handle);
    };
    window.addEventListener("dragenter", onEnter);
    window.addEventListener("dragover", onOver);
    window.addEventListener("dragleave", onLeave);
    window.addEventListener("drop", onDrop);
    return () => {
      window.removeEventListener("dragenter", onEnter);
      window.removeEventListener("dragover", onOver);
      window.removeEventListener("dragleave", onLeave);
      window.removeEventListener("drop", onDrop);
    };
  }, []);

  // Saves

  useEffect(() => {
    if(running) {
      dispatch(queryStates());
    }
  }, [running, state.bootId, dispatch]);

  // The game's picture in the list is its last save's.
  useEffect(() => {
    if(gameEntry.current && lastSavePicture) {
      setGamePicture(gameEntry.current, lastSavePicture).then(updateGames, () => {});
    }
  }, [state.slots, updateGames]);

  // The keyboard and controllers

  const shortcut = (code: string) => {
    switch(code) {
    case "Escape":
      if(!panel) {
        return false;
      }
      setPanel(null);
      focusCanvas();
      return true;
    case "F2":
      if(canSave) dispatch(saveState(state.currentSlot));
      return running;
    case "F4":
      if(canLoad) dispatch(loadState(state.currentSlot));
      return running;
    case "KeyP":
      if(running) setPaused(!state.paused);
      return running;
    case "KeyM":
      changePreferences({ muted: !preferences.muted });
      return true;
    default:
      return false;
    }
  };
  const shortcutNow = useRef(shortcut);
  shortcutNow.current = shortcut;

  // Before the next key can come
  useLayoutEffect(() => {
    if(!inGame) {
      return;
    }
    const onKeyDown = (event: KeyboardEvent) => {
      if(event.ctrlKey || event.altKey || event.metaKey) {
        return;
      }
      if(keyboard.keyDown(event)) {
        event.preventDefault();
        return;
      }
      const isTyping = isForPage(event.target, event.code) && !/^(Escape|F\d+)$/.test(event.code);
      if(!event.repeat && !isTyping && !findAction(keyboard.bindings, event.code) && shortcutNow.current(event.code)) {
        event.preventDefault();
      }
    };
    const onKeyUp = (event: KeyboardEvent) => keyboard.keyUp(event);
    // The page doesn't hear of a key that's released elsewhere.
    const release = () => keyboard.release();
    window.addEventListener("keydown", onKeyDown);
    window.addEventListener("keyup", onKeyUp);
    window.addEventListener("blur", release);
    const stopGamepads = pollGamepads(pad);
    return () => {
      window.removeEventListener("keydown", onKeyDown);
      window.removeEventListener("keyup", onKeyUp);
      window.removeEventListener("blur", release);
      stopGamepads();
      keyboard.release();
      pad.releaseAll();
    };
  }, [inGame, keyboard, pad]);

  // The page being hidden or closed

  const pausedByPage = useRef(false);
  const visibilityChanged = () => {
    if(document.hidden) {
      pad.releaseAll();
      keyboard.release();
      if(preferences.pauseWhenHidden && !state.paused) {
        pausedByPage.current = true;
        setPaused(true);
      }
    } else if(pausedByPage.current) {
      pausedByPage.current = false;
      setPaused(false);
    }
  };
  const visibilityChangedNow = useRef(visibilityChanged);
  visibilityChangedNow.current = visibilityChanged;
  useEffect(() => {
    if(!running) {
      return;
    }
    const onVisibility = () => visibilityChangedNow.current();
    // Starting takes a while: the player may be elsewhere by now.
    if(document.hidden) {
      onVisibility();
    }
    document.addEventListener("visibilitychange", onVisibility);
    return () => document.removeEventListener("visibilitychange", onVisibility);
  }, [running]);

  useEffect(() => {
    if(!running) {
      return;
    }
    const onBeforeUnload = (event: BeforeUnloadEvent) => {
      event.preventDefault();
      event.returnValue = "";
    };
    window.addEventListener("beforeunload", onBeforeUnload);
    return () => window.removeEventListener("beforeunload", onBeforeUnload);
  }, [running]);

  // Playing with a controller doesn't keep the screen on.
  useEffect(() => {
    const wakeLock = (navigator as any).wakeLock;
    if(!running || state.paused || !wakeLock) {
      return;
    }
    let lock: any = null;
    let ended = false;
    const request = async () => {
      if(document.hidden) {
        return;
      }
      try {
        lock = await wakeLock.request("screen");
        if(ended) lock.release();
      } catch {
        // Not allowed, or the battery is low.
      }
    };
    request();
    document.addEventListener("visibilitychange", request);
    return () => {
      ended = true;
      document.removeEventListener("visibilitychange", request);
      lock?.release();
    };
  }, [running, state.paused]);

  // Sound and picture

  useEffect(() => {
    // Not only the first time: phones stop the sound for a call.
    const events = ["pointerup", "keydown"];
    events.forEach((name) => window.addEventListener(name, resumeSound, true));
    return () => events.forEach((name) => window.removeEventListener(name, resumeSound, true));
  }, []);

  useEffect(() => {
    if(!running) {
      return;
    }
    // A game that was dropped on the page, without a click
    const timer = window.setTimeout(() => {
      if(isSoundBlocked()) {
        dispatch(showMessage("Click the game to turn its sound on."));
      }
    }, 1000);
    return () => window.clearTimeout(timer);
  }, [running, state.bootId, dispatch]);

  useEffect(() => {
    if(state.moduleReady) {
      PlayModule.soundOutput.setVolume(preferences.muted ? 0 : preferences.volume * preferences.volume);
    }
  }, [state.moduleReady, preferences.muted, preferences.volume]);

  useEffect(() => {
    if(!state.moduleReady || !picture.current || typeof ResizeObserver === "undefined") {
      return;
    }
    let timer = 0;
    let lastSize = "";
    const element = picture.current;
    const resize = () => {
      let width = element.clientWidth * window.devicePixelRatio;
      let height = element.clientHeight * window.devicePixelRatio;
      const scale = Math.min(1, MAX_PICTURE_SIZE / Math.max(width, height, 1));
      width = Math.round(width * scale);
      height = Math.round(height * scale);
      if(width > 0 && height > 0 && `${width}x${height}` !== lastSize) {
        lastSize = `${width}x${height}`;
        PlayModule.setPictureSize(width, height);
      }
    };
    const resizeSoon = () => {
      window.clearTimeout(timer);
      timer = window.setTimeout(resize, 100);
    };
    const observer = new ResizeObserver(resizeSoon);
    observer.observe(element);
    // On a screen with other pixels, the element's size is the same.
    window.addEventListener("resize", resizeSoon);
    return () => {
      window.clearTimeout(timer);
      window.removeEventListener("resize", resizeSoon);
      observer.disconnect();
    };
  }, [state.moduleReady]);

  useEffect(() => {
    const onChange = () => setFullscreen(document.fullscreenElement != null);
    document.addEventListener("fullscreenchange", onChange);
    return () => document.removeEventListener("fullscreenchange", onChange);
  }, []);

  const toggleFullscreen = async () => {
    try {
      if(document.fullscreenElement) {
        await document.exitFullscreen();
      } else {
        await stage.current?.requestFullscreen();
      }
    } catch {
      // The browser can refuse.
    }
  };
  // iPhones have none.
  const canFullscreen = typeof Element.prototype.requestFullscreen === "function";

  // In full screen, the bar goes away until the pointer moves.
  useEffect(() => {
    setIdle(false);
    if(!fullscreen || panel) {
      return;
    }
    let timer = window.setTimeout(() => setIdle(true), IDLE_MS);
    const onPointer = () => {
      setIdle(false);
      window.clearTimeout(timer);
      timer = window.setTimeout(() => setIdle(true), IDLE_MS);
    };
    window.addEventListener("pointermove", onPointer);
    window.addEventListener("pointerdown", onPointer);
    window.addEventListener("focusin", onPointer);
    return () => {
      window.clearTimeout(timer);
      window.removeEventListener("pointermove", onPointer);
      window.removeEventListener("pointerdown", onPointer);
      window.removeEventListener("focusin", onPointer);
    };
  }, [fullscreen, panel]);

  useEffect(() => {
    setMessageShown(true);
    const timer = window.setTimeout(() => setMessageShown(false), state.warning ? WARNING_MS : MESSAGE_MS);
    return () => window.clearTimeout(timer);
  }, [state.messageId, state.warning]);

  useEffect(() => {
    document.title = playing ? `${state.fileName} - Play` : "Play";
    if(!playing) {
      setPanel(null);
    }
  }, [playing, state.fileName]);

  useEffect(() => {
    if(!running) {
      setAway(false);
      setQuestion(null);
    }
  }, [running]);

  const [coarsePointer] = useState(() => typeof window.matchMedia === "function" && window.matchMedia("(pointer: coarse)").matches);
  const showTouchPad = inGame && (preferences.touchControls === "on"
    || (preferences.touchControls === "auto" && coarsePointer && gamepads.length === 0));

  // Clicks give the keyboard back to the game.
  const tool = (action: () => void) => () => {
    action();
    focusCanvas();
  };
  const volume = preferences.muted ? 0 : preferences.volume;
  const questionBox = question ? (
    <Question title={question.title} text={question.text} action={question.action} cancel={question.cancel} onAnswer={question.answer} />
  ) : null;

  return (
    <div className={playing ? "app app-playing" : "app"}>
      <header className="topbar">
        <p className="brand"><Logo />Play</p>
        {playing ? <p className="now-playing" title={state.fileName}>{state.fileName}</p> : null}
        {playing ? (
          <FileButton
            label="Open a game"
            accept={GAME_EXTENSIONS.join(",")}
            disabled={!canOpen}
            pick={pickFile}
            onFile={(file) => openFile(file)}
          >
            <Icon name="open" />
            Open another
          </FileButton>
        ) : null}
      </header>
      {playing ? null : (
        <Home
          state={state}
          games={games}
          canOpen={canOpen}
          onContinue={running ? goToGame : undefined}
          pick={pickFile}
          onFile={(file) => openFile(file)}
          onGame={openRecent}
          onForget={forget}
          onCardImport={importCard}
          onUpdate={update}
          onInstall={() => install((canInstall) => dispatch(installPossible(canInstall)))}
        />
      )}
      {/* Always there: the emulator takes the canvas over when it starts. */}
      <div
        ref={stage}
        id="stage"
        className={`stage ${playing ? "" : "stage-hidden"} ${panel ? "stage-with-panel" : ""} ${idle ? "stage-idle" : ""} ${showTouchPad ? "stage-touch" : ""}`}
        role="region"
        aria-label="Game"
        aria-hidden={!playing}
      >
        <div className="screen">
          <div className="picture" ref={picture} onPointerDown={() => window.setTimeout(focusCanvas, 0)}>
            <canvas id="outputCanvas" width={640} height={480} tabIndex={0} aria-label="Game picture"></canvas>
            {state.status === "booting" ? (
              <div className="overlay"><span className="spinner" aria-hidden="true" /><p>{state.message}</p></div>
            ) : null}
            {running && state.paused ? (
              <div className="overlay">
                <button type="button" className="resume" aria-label="Resume the game" onClick={tool(() => setPaused(false))}>
                  <Icon name="play" />
                </button>
              </div>
            ) : null}
          </div>
          {showTouchPad ? <TouchPad pad={pad} /> : null}
          <p className={`toast ${messageShown && state.status === "running" && state.message !== "Running." ? "toast-shown" : ""} ${state.warning ? "toast-warning" : ""}`} role="status">{state.message}</p>
        </div>
        {panel && running ? (
          <aside className="panel" aria-labelledby="panel-title">
            <div className="panel-header">
              <h2 id="panel-title">{PANELS.filter(({ name }) => name === panel)[0].label}</h2>
              <button type="button" className="icon-button" aria-label="Close" onClick={tool(() => setPanel(null))}><Icon name="close" /></button>
            </div>
            <div className="panel-body">
              {panel === "saves" ? <SavesPanel state={state} onCardImport={importCard} /> : null}
              {panel === "settings" ? <SettingsPanel preferences={preferences} onPreferences={changePreferences} /> : null}
              {panel === "controls" ? <ControlsPanel gamepads={gamepads} preferences={preferences} onPreferences={changePreferences} /> : null}
            </div>
          </aside>
        ) : null}
        <div className="toolbar" role="toolbar" aria-label="Game controls">
          <div className="tools">
            <Tool label="Start page" icon="home" disabled={!running || state.stateBusy} onClick={goToStart} />
            <Tool
              label={state.paused ? "Resume" : "Pause"}
              icon={state.paused ? "play" : "pause"}
              shortcut="P"
              disabled={!running}
              onClick={tool(() => setPaused(!state.paused))}
            />
            <Tool label="Restart" icon="restart" disabled={!running || state.stateBusy} onClick={tool(restart)} />
            <Tool label="Save" icon="save" shortcut="F2" disabled={!canSave} onClick={tool(() => dispatch(saveState(state.currentSlot)))}>
              <span className="tool-text">Save</span>
            </Tool>
            <Tool label="Load" icon="load" shortcut="F4" disabled={!canLoad} onClick={tool(() => dispatch(loadState(state.currentSlot)))}>
              <span className="tool-text">Load</span>
            </Tool>
            <span className="slot-badge" title="The slot that saving and loading use">{`Slot ${state.currentSlot + 1}`}</span>
          </div>
          <div className="tools">
            <Stats paused={state.paused} />
            <Tool
              label={preferences.muted ? "Turn the sound on" : "Turn the sound off"}
              icon={volume === 0 ? "muted" : "volume"}
              shortcut="M"
              onClick={tool(() => changePreferences({ muted: !preferences.muted }))}
            />
            <input
              type="range"
              className="volume"
              aria-label="Volume"
              min={0}
              max={100}
              value={Math.round(volume * 100)}
              style={{ "--value": `${Math.round(volume * 100)}%` } as CSSProperties}
              onChange={(event) => changePreferences({ volume: Number(event.target.value) / 100, muted: false })}
              onPointerUp={focusCanvas}
            />
            {PANELS.map(({ name, label, icon }) => (
              <Tool
                key={name}
                label={label}
                icon={icon}
                pressed={panel === name}
                disabled={!running}
                onClick={panel === name ? tool(() => setPanel(null)) : () => setPanel(name)}
              />
            ))}
            {canFullscreen ? (
              <Tool
                label={fullscreen ? "Leave full screen" : "Full screen"}
                icon={fullscreen ? "windowed" : "fullscreen"}
                onClick={tool(toggleFullscreen)}
              />
            ) : null}
          </div>
        </div>
        {/* In here, since full screen only shows what's inside. */}
        {playing ? questionBox : null}
      </div>
      {playing ? null : questionBox}
      {dragging ? (
        <div className="drop-hint" aria-hidden="true">
          <Icon name="disc" />
          <p>{running ? "Drop a game or a save" : "Drop your game, or a save"}</p>
        </div>
      ) : null}
    </div>
  );
}

export default App;
