function isPrime(n: number32): boolean {
  if (n < 2) {
    return false;
  }
  for (let d: number32 = 2; d * d <= n; d++) {
    if (n % d === 0) {
      return false;
    }
  }
  return true;
}
let count: number32 = 0;
for (let n: number32 = 0; n < 8000000; n++) {
  if (isPrime(n)) {
    count++;
  }
}
console.log(count);
