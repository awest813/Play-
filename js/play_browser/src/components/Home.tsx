import { useEffect, useState } from "react";
import { PlayState } from "../Actions";
import { RecentGame } from "../Library";
import { FileButton } from "./FileButton";
import { Icon } from "./Icon";
import { MemoryCards } from "./MemoryCards";

export const GAME_EXTENSIONS = [".iso", ".cso", ".chd", ".isz", ".bin", ".elf"];

function whenPlayed(time: number) {
  const day = 24 * 60 * 60 * 1000;
  const midnight = new Date().setHours(0, 0, 0, 0);
  if(time >= midnight) {
    return "Played today";
  }
  if(time >= midnight - day) {
    return "Played yesterday";
  }
  return `Played ${new Date(time).toLocaleDateString()}`;
}

function GamePicture({ picture }: { picture: Blob | null }) {
  const [url, setUrl] = useState("");
  useEffect(() => {
    if(!picture) {
      setUrl("");
      return;
    }
    const next = URL.createObjectURL(picture);
    setUrl(next);
    return () => URL.revokeObjectURL(next);
  }, [picture]);
  return url ? <img src={url} alt="" /> : <Icon name="disc" />;
}

type Props = {
  state: PlayState,
  games: RecentGame[],
  canOpen: boolean,
  // Goes back to the game that waits, if there is one
  onContinue?: () => void,
  pick?: () => void,
  onFile: (file: File) => void,
  onGame: (game: RecentGame) => void,
  onForget: (game: RecentGame) => void,
  onCardImport: (file: File, card: number) => void,
  onUpdate: () => void,
  onInstall: () => void,
};

export function Home({ state, games, canOpen, onContinue, pick, onFile, onGame, onForget, onCardImport, onUpdate, onInstall }: Props) {
  const cannotRun = state.status === "error" && !state.moduleReady;
  return (
    <main className="home">
      <section className="hero">
        <h1>Play PlayStation 2 games in your browser</h1>
        <p className="lede">Open a disc image you made from your own game. It stays on this device, and no BIOS file is needed.</p>
        {onContinue ? (
          <div className="waiting">
            <p className="waiting-text">
              <span className="waiting-name">{state.fileName}</span>
              <span className="waiting-state">Paused</span>
            </p>
            <button type="button" className="button button-primary" onClick={onContinue}>
              <Icon name="play" />
              Continue
            </button>
          </div>
        ) : null}
        {state.hasNewVersion && !onContinue ? (
          <div className="notice notice-row">
            <p>A new version of Play is ready.</p>
            <button type="button" className="button" onClick={onUpdate}>
              <Icon name="restart" />
              Use it now
            </button>
          </div>
        ) : null}
        {cannotRun ? (
          <div className="notice notice-error" role="alert">
            <h2>{state.canReload ? "The emulator isn't running" : "Play can't run here"}</h2>
            <p>{state.message}</p>
            {state.canReload ? (
              <button type="button" className="button" onClick={() => window.location.reload()}>
                <Icon name="restart" />
                Reload the page
              </button>
            ) : null}
          </div>
        ) : (
          <div className="drop-zone">
            <FileButton
              label="Open a game"
              accept={GAME_EXTENSIONS.join(",")}
              className={`button button-large ${onContinue ? "" : "button-primary"}`}
              disabled={!canOpen}
              pick={pick}
              onFile={onFile}
            >
              <Icon name="open" />
              {state.moduleReady ? onContinue ? "Open another game" : "Open a game" : "Getting ready..."}
            </FileButton>
            <p className="drop-advice">or drop it anywhere on this page</p>
            <p className="formats">ISO, CSO, CHD, ISZ, BIN or ELF</p>
          </div>
        )}
        {!cannotRun && state.warning ? <p className="notice notice-error" role="alert">{state.message}</p> : null}
      </section>
      {games.length !== 0 && !cannotRun ? (
        <section className="recent" aria-labelledby="recent-title">
          <h2 id="recent-title">Recent games</h2>
          <ul className="games">
            {games.map((game) => (
              <li className="game" key={game.id}>
                <button type="button" className="game-open" disabled={!canOpen} onClick={() => onGame(game)}>
                  <span className="game-picture"><GamePicture picture={game.picture} /></span>
                  <span className="game-name">{game.name.replace(/\.[^.]+$/, "")}</span>
                  <span className="game-time">{whenPlayed(game.playedAt)}</span>
                </button>
                <button
                  type="button"
                  className="icon-button game-forget"
                  aria-label={`Remove ${game.name} from this list`}
                  title="Remove from this list"
                  onClick={() => onForget(game)}
                >
                  <Icon name="close" />
                </button>
              </li>
            ))}
          </ul>
        </section>
      ) : null}
      {state.moduleReady ? (
        <section className="recent cards" aria-labelledby="cards-title">
          <h2 id="cards-title">Saves on the memory cards</h2>
          <p className="cards-note">
            {state.statePersistent
              ? "What games save themselves. It stays in this browser: download what matters, since clearing its data removes it. Saves from other emulators and from memory card tools can be added."
              : "What games save themselves. This browser doesn't let the page keep files, so it lasts until the page closes: download what you want to keep."}
          </p>
          <MemoryCards state={state} onImport={onCardImport} />
        </section>
      ) : null}
      {state.canInstall && !cannotRun ? (
        <section className="notice notice-row" aria-labelledby="install-title">
          <div>
            <h2 id="install-title">Play as an app</h2>
            <p>It gets its own window and icon, and works without a connection. Your saves are the same ones.</p>
          </div>
          <button type="button" className="button" onClick={onInstall}>
            <Icon name="load" />
            Install
          </button>
        </section>
      ) : null}
      <footer className="footer">
        <p>The web version is an experiment: it's slower than the apps for computers and phones, and runs fewer games. It works in Chrome, Edge and Firefox.</p>
        <nav aria-label="Project">
          <a href="https://github.com/awest813/Play-" target="_blank" rel="noopener noreferrer">Source</a>
          <a href="https://purei.org" target="_blank" rel="noopener noreferrer">Original project</a>
          <a href="https://github.com/jpd002/Play-Compatibility/issues" target="_blank" rel="noopener noreferrer">Compatibility</a>
          <span className="version">{`Version ${process.env.REACT_APP_VERSION || "dev"}`}</span>
        </nav>
      </footer>
    </main>
  );
}
