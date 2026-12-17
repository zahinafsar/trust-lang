fn escape(cr: f64, ci: f64) -> f64 {
    let mut zr: f64 = 0.0;
    let mut zi: f64 = 0.0;
    let mut i: f64 = 0.0;
    while i < 500.0 && zr * zr + zi * zi <= 4.0 {
        let next = zr * zr - zi * zi + cr;
        zi = 2.0 * zr * zi + ci;
        zr = next;
        i += 1.0;
    }
    i
}
fn main() {
    let mut total: f64 = 0.0;
    let mut y: f64 = 0.0;
    while y < 2000.0 {
        let mut x: f64 = 0.0;
        while x < 2000.0 {
            total += escape(x / 2000.0 * 3.0 - 2.0, y / 2000.0 * 2.0 - 1.0);
            x += 1.0;
        }
        y += 1.0;
    }
    println!("{}", total);
}
