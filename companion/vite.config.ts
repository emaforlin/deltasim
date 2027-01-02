import { defineConfig } from "vitest/config";
import react from "@vitejs/plugin-react";
import tailwindcss from "@tailwindcss/vite";

export default defineConfig({
  plugins: [react(), tailwindcss()],
  clearScreen: false, // keeps cargo's errors on screen in `npm run tauri dev`
  server: {
    port: 5174, // devUrl in src-tauri/tauri.conf.json
    strictPort: true,
    watch: { ignored: ["**/src-tauri/**", "**/exporter-client/**", "**/target/**"] },
  },
  test: {
    environment: "node",
    include: ["tests/**/*.test.{ts,tsx}"],
  },
});
