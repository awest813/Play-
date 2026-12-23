import { useState } from "react";
import { PlayState, StateSlot, deleteState, downloadState, importStateFile, loadState, saveState, selectSlot, useAppDispatch } from "../Actions";
import { FileButton } from "./FileButton";
import { Icon } from "./Icon";

function describe(slot: StateSlot) {
  if(!slot.exists) {
    return "Empty";
  }
  if(slot.problem) {
    return slot.problem;
  }
  return slot.savedAt ? new Date(slot.savedAt).toLocaleString([], { dateStyle: "medium", timeStyle: "short" } as any) : "Saved";
}

export function SavesPanel({ state }: { state: PlayState }) {
  const dispatch = useAppDispatch();
  // The slot whose deletion is to be confirmed
  const [deleting, setDeleting] = useState(-1);
  const busy = state.stateBusy;
  const current = state.slots[state.currentSlot];

  if(!current) {
    return <p className="panel-note">Looking for saves...</p>;
  }
  const { slot } = current;
  return (
    <>
      <p className="panel-note">
        {state.statePersistent
          ? "A save keeps the game exactly as it is. Saves stay in this browser: download the ones that matter, since clearing its data removes them."
          : "This browser doesn't let the page keep files, as in a private window: saves last until the page closes. Download the ones you want to keep."}
      </p>
      <div className="slots" role="radiogroup" aria-label="Save slots">
        {state.slots.map((other) => (
          <button
            type="button"
            role="radio"
            aria-checked={other === current}
            className="slot"
            key={other.slot}
            onClick={() => {
              dispatch(selectSlot(other.slot));
              setDeleting(-1);
            }}
          >
            <span className="slot-picture">
              {other.picture ? <img src={other.picture} alt="" /> : <span aria-hidden="true">{other.slot + 1}</span>}
            </span>
            <span className="slot-name">{`Slot ${other.slot + 1}`}</span>
            <span className="slot-detail">{describe(other)}</span>
          </button>
        ))}
      </div>
      <div className="slot-actions" role="group" aria-label={`Slot ${slot + 1}`}>
        <button type="button" className="button button-primary" disabled={busy} onClick={() => dispatch(saveState(slot))}>
          {current.exists ? "Save over it" : "Save here"}
        </button>
        <button type="button" className="button" disabled={busy || !current.exists || current.problem !== ""} onClick={() => dispatch(loadState(slot))}>
          Load it
        </button>
        <button type="button" className="button" disabled={busy || !current.exists} onClick={() => dispatch(downloadState(slot))}>
          <Icon name="load" />
          Download
        </button>
        <FileButton label="Open a save" accept=".zip" disabled={busy} onFile={(file) => dispatch(importStateFile({ file, slot }))}>
          <Icon name="open" />
          Open a file
        </FileButton>
        {deleting === slot ? (
          <button
            type="button"
            className="button button-danger"
            disabled={busy}
            onClick={() => {
              setDeleting(-1);
              dispatch(deleteState(slot));
            }}
          >
            Delete for good?
          </button>
        ) : (
          <button type="button" className="button" disabled={busy || !current.exists} onClick={() => setDeleting(slot)}>
            Delete
          </button>
        )}
      </div>
    </>
  );
}
