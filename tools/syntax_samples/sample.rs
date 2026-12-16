use std::collections::HashMap;
use std::fmt::{self, Display};

/// A word count over some text.
#[derive(Debug, Clone, Default)]
pub struct Counter<'a> {
    counts: HashMap<&'a str, usize>,
    total: u64,
}

pub enum Event {
    Word(String),
    Number { value: f64, exact: bool },
    End,
}

impl<'a> Counter<'a> {
    pub fn new() -> Self {
        Self { counts: HashMap::new(), total: 0 }
    }

    pub fn add(&mut self, text: &'a str) -> &mut Self {
        for word in text.split_whitespace() {
            *self.counts.entry(word).or_insert(0) += 1;
            self.total += 1;
        }
        self
    }

    fn most_common(&self) -> Option<(&&'a str, &usize)> {
        self.counts.iter().max_by_key(|(_, &n)| n)
    }
}

impl Display for Counter<'_> {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        write!(f, "{} words", self.total)
    }
}

const LIMIT: usize = 1_000;
static GREETING: &str = "hello \"world\"\n";

fn main() {
    let mut counter = Counter::new();
    counter.add("a b a").add(r#"raw "text""#);
    let ch = 'x';
    let mask = 0xFF_u8 & 0b1010;
    if let Some((word, n)) = counter.most_common() {
        println!("{word}: {n} ({ch}, {mask}, {:.2})", 3.5e2_f64);
    }
    match counter.total {
        0 => eprintln!("empty"),
        n if n > LIMIT as u64 => panic!("too many: {}", n),
        _ => {}
    }
    /* block /* nested */ comment */
    let _greeting = GREETING.to_uppercase();
}
