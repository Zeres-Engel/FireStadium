/**
 * Logo Trống Đồng Đông Sơn — mặt trời 12 cánh với vòng họa tiết và ngôi sao trung tâm.
 * Vẽ thuần SVG nên sắc nét ở mọi kích thước.
 */
export default function BronzeLogo({ size = 40 }: { size?: number }) {
  const c = 32; // tâm
  const gold = "#e9c46a";
  const bronze = "#c9a14d";
  const dark = "#6e4f1f";

  const star = (points: number, r1: number, r2: number, rotation = 0) => {
    const step = Math.PI / points;
    const coords: string[] = [];
    for (let i = 0; i < points * 2; i++) {
      const r = i % 2 === 0 ? r1 : r2;
      const a = i * step + rotation;
      coords.push(`${(c + r * Math.cos(a)).toFixed(2)},${(c + r * Math.sin(a)).toFixed(2)}`);
    }
    return coords.join(" ");
  };

  const rays = Array.from({ length: 12 }).map((_, i) => {
    const a = (i * 30 * Math.PI) / 180;
    return {
      x1: (c + 18 * Math.cos(a)).toFixed(2),
      y1: (c + 18 * Math.sin(a)).toFixed(2),
      x2: (c + 27 * Math.cos(a)).toFixed(2),
      y2: (c + 27 * Math.sin(a)).toFixed(2),
    };
  });

  return (
    <svg
      width={size}
      height={size}
      viewBox="0 0 64 64"
      className="brand__logo"
      aria-label="Bronze Drum Stadium logo"
    >
      <circle cx={c} cy={c} r={30} fill={dark} opacity={0.9} />
      <circle
        cx={c}
        cy={c}
        r={30}
        fill="none"
        stroke={bronze}
        strokeWidth={1.5}
        opacity={0.6}
      />
      <circle
        cx={c}
        cy={c}
        r={27.5}
        fill="none"
        stroke={gold}
        strokeWidth={0.8}
        strokeDasharray="2 2"
        opacity={0.8}
      />
      {/* 12 tia mặt trời */}
      <g stroke={gold} strokeWidth={1.4} strokeLinecap="round">
        {rays.map((r, i) => (
          <line key={i} x1={r.x1} y1={r.y1} x2={r.x2} y2={r.y2} />
        ))}
      </g>
      {/* ngôi sao trung tâm */}
      <polygon points={star(5, 13, 6.5, -Math.PI / 2)} fill={gold} />
      <polygon
        points={star(5, 13, 6.5, -Math.PI / 2)}
        fill="none"
        stroke={bronze}
        strokeWidth={0.5}
      />
      <circle cx={c} cy={c} r={2.5} fill={gold} />
    </svg>
  );
}