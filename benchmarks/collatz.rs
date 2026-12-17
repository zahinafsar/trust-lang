fn main() {
    let mut best: i64 = 0;
    let mut best_start: i64 = 0;
    let mut start: i64 = 1;
    while start < 10000000 {
        let mut n: i64 = start;
        let mut steps: i64 = 0;
        while n != 1 {
            if n % 2 == 0 {
                n = n / 2;
            } else {
                n = n * 3 + 1;
            }
            steps += 1;
        }
        if steps > best {
            best = steps;
            best_start = start;
        }
        start += 1;
    }
    println!("{} {}", best_start, best);
}
