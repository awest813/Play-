import { useEffect, useState } from "react";
import { PlayState, deleteCardSave, downloadCardSave, queryCardSaves, useAppDispatch } from "../Actions";
import { CARD_FILE_EXTENSIONS, CardSave, describeSize } from "../MemoryCards";
import { FileButton } from "./FileButton";
import { Icon } from "./Icon";

type Props = {
  state: PlayState,
  onImport: (file: File, card: number) => void,
};

export function MemoryCards({ state, onImport }: Props) {
  const dispatch = useAppDispatch();
  // Games save without the page knowing.
  useEffect(() => {
    dispatch(queryCardSaves());
  }, [dispatch]);
  // The save whose deletion is to be confirmed
  const [deleting, setDeleting] = useState<CardSave | null>(null);
  const saves = state.cardSaves;
  const busy = state.cardBusy;
  // Few games use the second one: it's here when there is something on it.
  const cards = [0, 1].filter((card) => card === 0 || saves.some((save) => save.card === card));

  return (
    <>
      {cards.map((card) => {
        const own = saves.filter((save) => save.card === card);
        const name = `Memory card ${card + 1}`;
        return (
          <section className="card" key={card} aria-label={name}>
            <div className="card-header">
              <h3>{name}</h3>
              <FileButton
                label={`Add a save to memory card ${card + 1}`}
                accept={CARD_FILE_EXTENSIONS.join(",")}
                disabled={busy}
                onFile={(file) => onImport(file, card)}
              >
                <Icon name="open" />
                Add a save
              </FileButton>
            </div>
            {own.length === 0 ? <p className="card-empty">Nothing on it yet.</p> : (
              <ul className="card-saves">
                {own.map((save) => (
                  <li className="card-save" key={save.id}>
                    <span className="card-save-text">
                      <span className="card-save-title">{save.title}</span>
                      <span className="card-save-detail">
                        {save.title === save.name ? describeSize(save.size) : `${save.name}, ${describeSize(save.size)}`}
                      </span>
                    </span>
                    <button
                      type="button"
                      className="button"
                      disabled={busy}
                      aria-label={`Download ${save.title}`}
                      onClick={() => dispatch(downloadCardSave(save))}
                    >
                      <Icon name="load" />
                      Download
                    </button>
                    {deleting === save ? (
                      <button
                        type="button"
                        className="button button-danger"
                        disabled={busy}
                        aria-label={`Delete ${save.title} for good?`}
                        onClick={() => {
                          setDeleting(null);
                          dispatch(deleteCardSave(save));
                        }}
                      >
                        For good?
                      </button>
                    ) : (
                      <button
                        type="button"
                        className="button"
                        disabled={busy}
                        aria-label={`Delete ${save.title}`}
                        onClick={() => setDeleting(save)}
                      >
                        Delete
                      </button>
                    )}
                  </li>
                ))}
              </ul>
            )}
          </section>
        );
      })}
    </>
  );
}
