function fibonacci(n: number32): number32 {
  if (n < 2) {
    return n;
  }
  return fibonacci(n - 1) + fibonacci(n - 2);
}

function average(a: number, b: number) {
  return (a + b) / 2;
}

const name = "trust";
console.log("hello from", name);
console.log("fibonacci(30) =", fibonacci(30));
console.log("average =", average(1, 2));

let total: number64 = 0;
for (let i: number32 = 0; i < 10; i++) {
  if (i % 2 === 0) {
    continue;
  }
  total += i;
}
console.log("sum of odd numbers below 10 =", total);
console.log(0.1 + 0.2, 1e21, total > 20 && total < 30);
