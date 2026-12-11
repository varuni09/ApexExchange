/** @type {import('tailwindcss').Config} */
export default {
  content: ['./index.html', './src/**/*.{ts,tsx}'],
  theme: {
    extend: {
      colors: { bg: '#0a0f1d', panel: '#111828', line: '#26314a', dim: '#93a0ba', ink: '#eef1f8', buy: '#38d3a0', sell: '#ff6b7d', accent: '#e2c383', violet: '#8ea2ff', warn: '#f0a95b' },
      fontFamily: { sans: ['"Instrument Sans"', 'system-ui', 'sans-serif'], display: ['"Newsreader"', 'Georgia', 'serif'], mono: ['"JetBrains Mono"', 'ui-monospace', 'Menlo', 'monospace'] },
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
