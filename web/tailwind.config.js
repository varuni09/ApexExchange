/** @type {import('tailwindcss').Config} */
export default {
  content: ['./index.html', './src/**/*.{ts,tsx}'],
  theme: {
    extend: {
      colors: { bg: '#07090d', panel: '#0e131a', line: '#1f2833', dim: '#8896a8', ink: '#dfe6f0', buy: '#2fd17f', sell: '#ff5d55', accent: '#6ab0ff', violet: '#9b8cff', warn: '#e0b04a' },
      fontFamily: { sans: ['Inter', 'ui-sans-serif', 'system-ui', 'Segoe UI', 'sans-serif'], mono: ['ui-monospace', 'SF Mono', 'Menlo', 'Consolas', 'monospace'] },
      keyframes: {
        flashBuy: { '0%': { backgroundColor: 'rgba(47,209,127,.35)' }, '100%': { backgroundColor: 'transparent' } },
        flashSell: { '0%': { backgroundColor: 'rgba(255,93,85,.35)' }, '100%': { backgroundColor: 'transparent' } },
        floatIn: { '0%': { opacity: '0', transform: 'translateY(14px)' }, '100%': { opacity: '1', transform: 'none' } },
        pulseDot: { '0%,100%': { opacity: '1' }, '50%': { opacity: '.35' } },
      },
      animation: { flashBuy: 'flashBuy .9s ease-out', flashSell: 'flashSell .9s ease-out', floatIn: 'floatIn .6s ease-out both', pulseDot: 'pulseDot 1.6s ease-in-out infinite' },
    },
  },
  plugins: [],
};
