export interface Level { price: number; qty: number; orders: number }
export interface DepthPoint { price: number; cum: number }

/** Cumulative quantity from the touch outward (levels are best-first). */
export function cumulative(levels: readonly Level[], max = 20): DepthPoint[] {
  let cum = 0;
  return levels.slice(0, max).map((l) => ({ price: l.price, cum: (cum += l.qty) }));
}

export interface DepthGeometry { bidPath: string; askPath: string; maxCum: number; minPrice: number; maxPrice: number }

/** Step-area SVG paths for a depth chart of width w and height h. Pure function, no DOM. */
export function depthGeometry(bids: readonly Level[], asks: readonly Level[], w: number, h: number, max = 20): DepthGeometry | null {
  const b = cumulative(bids, max);
  const a = cumulative(asks, max);
  if (b.length === 0 && a.length === 0) return null;
  const prices = [...b, ...a].map((p) => p.price);
  const minPrice = Math.min(...prices);
  const maxPrice = Math.max(...prices);
  const maxCum = Math.max(1, ...b.map((p) => p.cum), ...a.map((p) => p.cum));
  const span = Math.max(1, maxPrice - minPrice);
  const x = (p: number) => +(((p - minPrice) / span) * w).toFixed(2);
  const y = (c: number) => +(h - (c / maxCum) * h).toFixed(2);
  const area = (pts: DepthPoint[]): string => {
    if (pts.length === 0) return '';
    let d = `M ${x(pts[0]!.price)} ${h}`;
    let prev = 0;
    for (const p of pts) { d += ` L ${x(p.price)} ${y(prev)} L ${x(p.price)} ${y(p.cum)}`; prev = p.cum; }
    return d + ` L ${x(pts[pts.length - 1]!.price)} ${h} Z`;
  };
  // Bids are drawn from the touch outward too: reverse so the path starts at the lowest price.
  const bidPts = [...b].reverse();
  let bd = '';
  if (bidPts.length) {
    bd = `M ${x(bidPts[0]!.price)} ${h}`;
    bidPts.forEach((p, i) => { const next = bidPts[i + 1]; bd += ` L ${x(p.price)} ${y(p.cum)}` + (next ? ` L ${x(next.price)} ${y(p.cum)}` : ''); });
    bd += ` L ${x(bidPts[bidPts.length - 1]!.price)} ${h} Z`;
  }
  return { bidPath: bd, askPath: area(a), maxCum, minPrice, maxPrice };
}
