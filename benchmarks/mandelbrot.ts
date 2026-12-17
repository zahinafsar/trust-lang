function escape(cr: number, ci: number): number {
  let zr = 0;
  let zi = 0;
  let i = 0;
  while (i < 500 && zr * zr + zi * zi <= 4) {
    const next = zr * zr - zi * zi + cr;
    zi = 2 * zr * zi + ci;
    zr = next;
    i++;
  }
  return i;
}
let total = 0;
for (let y = 0; y < 2000; y++) {
  for (let x = 0; x < 2000; x++) {
    total += escape(x / 2000 * 3 - 2, y / 2000 * 2 - 1);
  }
}
console.log(total);
