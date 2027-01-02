import { useLayoutEffect, useRef, useState } from "react";
import type { LogLine } from "../state/reducer.ts";
import { cardCls } from "./styles.ts";

export function LogPanel({ lines }: { lines: LogLine[] }) {
  const [open, setOpen] = useState(false);
  const box = useRef<HTMLDivElement>(null);
  const atEnd = useRef(true); // follows the log until the user scrolls up

  const last = lines.at(-1)?.seq;
  useLayoutEffect(() => {
    if (open && atEnd.current && box.current) box.current.scrollTop = box.current.scrollHeight;
  }, [open, last]);

  return (
    <details className={cardCls} onToggle={(event) => setOpen(event.currentTarget.open)}>
      <summary className="cursor-pointer font-semibold">Log</summary>
      {open && (
        <div
          ref={box}
          className="mt-2 h-52 overflow-y-auto font-mono text-xs select-text"
          onScroll={({ currentTarget: el }) => {
            atEnd.current = el.scrollHeight - el.scrollTop - el.clientHeight < 8;
          }}
        >
          {lines.map((line) => (
            <div
              key={line.seq}
              className={`break-words whitespace-pre-wrap ${line.level === "error" ? "text-danger-ink" : ""}`}
            >
              <span className="text-muted">
                {new Date(line.time).toLocaleTimeString("en-GB")}{" "}
              </span>
              {line.text}
            </div>
          ))}
        </div>
      )}
    </details>
  );
}
