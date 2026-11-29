import react from '@vitejs/plugin-react'
import { defineConfig } from 'vite'

// https://vite.dev/config/
export default defineConfig({
  plugins: [react()],
  define: {
    // Changes with every build (and dev server start), marking a new version
    __BUILD_ID__: JSON.stringify(Date.now().toString()),
  },
})
