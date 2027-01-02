import { Gauge } from "lucide-react";
import { dashStatus, gameStatus, linkStatus, type Status, type Tone } from "../state/format.ts";
import type { AppState } from "../state/reducer.ts";

const dotCls: Record<Tone, string> = {
  ok: "bg-ok",
  warn: "bg-warn",
  danger: "bg-danger",
  muted: "bg-muted",
};

export function Dot({ tone }: { tone: Tone }) {
  return <span aria-hidden className={`h-2 w-2 shrink-0 rounded-full ${dotCls[tone]}`} />;
}

export function StatusBar({ state }: { state: AppState }) {
  const link = linkStatus(state);
  const items: Status[] = link ? [link] : [dashStatus(state), gameStatus(state)];
  return (
    <header className="flex items-center gap-5 border-b border-line bg-panel px-4 py-2.5">
      <span className="flex h-7 w-7 items-center justify-center rounded-md bg-accent/15 text-accent">
        <Gauge size={17} aria-hidden />
      </span>
      <h1 className="-ml-2 flex-1 font-semibold">Delta Companion</h1>
      {items.map((item) => (
        <span key={item.bar} className="flex items-center gap-2">
          <Dot tone={item.tone} />
          {item.bar}
        </span>
      ))}
    </header>
  );
}
