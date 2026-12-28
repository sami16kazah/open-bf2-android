// What Cloudflare runs: the inbox (worker.js) and the one object that counts errors for it (errors.js).
import { DurableObject } from 'cloudflare:workers';
import worker from './worker.js';
import { Errors } from './errors.js';

export default worker;

export class Book extends DurableObject {
  constructor(ctx, env) {
    super(ctx, env);
    this.errors = new Errors(ctx.storage);
  }
  take(report) { return this.errors.take(report); }
  undo(ticket) { return this.errors.undo(ticket); }
  sweep() { return this.errors.sweep(); }
}
