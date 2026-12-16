"use strict"

const fs = require("fs")
const { join } = require("path")

const DEFAULTS = Object.freeze({ retries: 3, verbose: false })

// Reads a JSON file, or returns null.
function readJson(file, fallback = null) {
  try {
    const text = fs.readFileSync(join(__dirname, file), "utf8")
    return JSON.parse(text)
  } catch (err) {
    if (err.code === "ENOENT") return fallback
    throw err
  }
}

class Counter {
  #count = 0
  static instances = 0

  constructor(start = 0) {
    this.#count = start
    Counter.instances += 1
  }

  get value() {
    return this.#count
  }

  increment(by = 1) {
    this.#count += by
    return this
  }
}

const counter = new Counter(10).increment().increment(5)
const doubled = [1, 2, 3].map((n) => n * 2).filter(n => n > 2)
const ratio = counter.value / 2 / doubled.length
const pattern = /\bfoo(?:bar)?\b/g
const message = `count: ${counter.value}, items: ${doubled.join(", ")}`

async function* lines(stream) {
  for await (const chunk of stream) {
    yield chunk.toString().trim()
  }
}

module.exports = { readJson, Counter, lines, DEFAULTS, ratio, pattern, message, nothing: undefined, big: 12n, hex: 0xff }
