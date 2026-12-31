// The other half of pack.mjs, for the page: puts a packed file together again, while its parts still come in.
const NOWHERE = 0xffffffff;

export class Unpack {                                          // give() it the parts in their order; then whole is the file
  head = new Uint8Array(8); have = 0; records = null; record = 0; left = 0; at = 0; whole = null;

  give(part) {
    let p = 0;
    while (this.have < this.head.length && p < part.length) {  // first the numbers
      const k = Math.min(part.length - p, this.head.length - this.have);
      this.head.set(part.subarray(p, p + k), this.have);
      this.have += k;
      p += k;
      if (this.have < this.head.length) return;
      const [size, count] = new Uint32Array(this.head.buffer, 0, 2);
      if (!this.whole) {
        this.whole = new Uint8Array(size);
        const more = new Uint8Array(8 + 12 * count);
        more.set(this.head);
        this.head = more;
      } else {
        this.records = new Uint32Array(this.head.buffer, 8);
        this.left = this.records[0];
      }
    }
    if (!this.records) return;
    for (;;) {
      const k = Math.min(part.length - p, this.left);
      this.whole.set(part.subarray(p, p + k), this.at);
      p += k;
      this.at += k;
      if ((this.left -= k) || this.record >= this.records.length) return;
      const [, length, from] = this.records.subarray(this.record, this.record += 3);
      if (from !== NOWHERE) this.whole.copyWithin(this.at, from, from + length);
      this.at += length;
      this.left = this.records[this.record] ?? 0;
    }
  }
}
