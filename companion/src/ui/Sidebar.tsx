import { Gamepad2, LayoutDashboard, Settings } from "lucide-react";

// Firmware (#234) and Skin editor (#237) join when they are built.
const TABS = [
  { id: "dashboard", label: "Dashboard", icon: LayoutDashboard },
  { id: "controls", label: "Controls", icon: Gamepad2 },
  { id: "settings", label: "Settings", icon: Settings },
] as const;

export type Tab = (typeof TABS)[number]["id"];

export function Sidebar({ tab, onTab }: { tab: Tab; onTab: (tab: Tab) => void }) {
  return (
    <nav className="flex w-40 shrink-0 flex-col gap-1 border-r border-line bg-panel p-2">
      {TABS.map(({ id, label, icon: Icon }) => (
        <button
          key={id}
          type="button"
          aria-current={tab === id ? "page" : undefined}
          onClick={() => onTab(id)}
          className={
            "flex cursor-pointer items-center gap-2 rounded-md px-3 py-2 text-left transition-colors " +
            (tab === id ? "bg-accent/15 text-accent" : "hover:bg-control-hover")
          }
        >
          <Icon size={16} aria-hidden />
          {label}
        </button>
      ))}
    </nav>
  );
}
