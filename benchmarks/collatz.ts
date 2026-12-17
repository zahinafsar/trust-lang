let best: number64 = 0;
let bestStart: number64 = 0;
for (let start: number64 = 1; start < 10000000; start++) {
  let n: number64 = start;
  let steps: number64 = 0;
  while (n !== 1) {
    if (n % 2 === 0) {
      n = n / 2;
    } else {
      n = n * 3 + 1;
    }
    steps++;
  }
  if (steps > best) {
    best = steps;
    bestStart = start;
  }
}
console.log(bestStart, best);
