import { writeEvents, type LogEntry } from "./journal"
import * as path from "node:path"

export interface Options {
  model: string
  temperature?: number
  readonly tags: string[]
}

type Handler<T> = (input: T, signal?: AbortSignal) => Promise<void>

const MAX_RETRIES = 3
let attempts = 0

/**
 * Sends the messages and streams the answer.
 * @param request the incoming request
 */
export async function POST(request: Request): Promise<Response> {
  const { messages } = await request.json()
  const options: Options = { model: "local", tags: [] }

  const result = writeEvents({
    model: options.model,
    system: `You are ${options.tags.length > 0 ? "tagged" : "plain"}.`,
    messages: messages as LogEntry[],
    temperature: 0.7,
  })

  return result.toResponse()
}

export class Retrier<T> implements Iterable<T> {
  private items: T[] = []
  static readonly delay = 250

  constructor(public name: string, private limit = MAX_RETRIES) {}

  *[Symbol.iterator](): Iterator<T> {
    yield* this.items
  }

  async run(fn: () => Promise<T>): Promise<T | undefined> {
    while (attempts++ < this.limit) {
      try {
        return await fn()
      } catch (error) {
        console.error(`attempt ${attempts} failed`, error)
        await new Promise((resolve) => setTimeout(resolve, Retrier.delay))
      }
    }
    return undefined
  }
}

const isValid = (value: unknown): value is string =>
  typeof value === "string" && /^[a-z]+\d*$/i.test(value)

export default { POST, isValid, file: path.join("a", "b") }
