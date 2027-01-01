import { fileURLToPath } from "node:url"
import { defineConfig } from "vite"
import react from "@vitejs/plugin-react"

// GitHub Pages serves the root of the pages branch at /openslrr/.
// Keep the separate documentation app in docs/ and the .nojekyll file.
export default defineConfig({
  plugins: [react()],
  base: "./",
  build: {
    outDir: "..",
    emptyOutDir: false,
    assetsDir: "site",
    rollupOptions: {
      input: {
        home: fileURLToPath(new URL("./index.html", import.meta.url)),
        graphics: fileURLToPath(new URL("./graphics/index.html", import.meta.url)),
        launcher: fileURLToPath(new URL("./launcher/index.html", import.meta.url)),
      },
    },
  },
})
