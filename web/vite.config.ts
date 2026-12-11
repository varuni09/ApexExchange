import react from '@vitejs/plugin-react';
import { defineConfig } from 'vitest/config';

// Served from https://varuni09.github.io/ApexExchange/, so every asset URL carries the repository subpath.
export default defineConfig({
  base: '/ApexExchange/',
  plugins: [react()],
  build: { target: 'es2022', sourcemap: true },
  test: { include: ['src/**/*.test.ts'], environment: 'node' },
});
