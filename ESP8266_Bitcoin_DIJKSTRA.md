# The "Dijkstra" nonce idea (removed)

## The idea

An early version of this sketch tried to choose "promising" nonces with a small
graph search named after Dijkstra's shortest-path algorithm. It kept 16 nonces as
graph nodes and gave each edge a "distance" from the nonce difference and a
"hash similarity" score. It then started each batch of hashes at the node with
the smallest distance.

## Why it cannot work

- A share is found when the double SHA-256 of the block header is at or below a
  target. SHA-256 output behaves like a uniform random number. Each nonce has the
  same chance to win, about `target / 2^256`, and that chance does not depend on
  any other nonce.
- So the order in which you try nonces cannot change the expected number of
  hashes per share. Every order of distinct nonces gives the same expected work.
- The "hash similarity" compared bytes of the nonces, not of any hash. A fake
  "quick hash" was not SHA-256 and had no link to the real result.
- The distance sums were unsigned and underflowed, so the "shortest path" was
  noise. The "Dijkstra efficiency %" only counted filled graph slots.
- The batches jumped between overlapping ranges, so some nonces were hashed
  twice. That made it worse than a plain counter, which never repeats a nonce.

## What the code does now

The graph code was removed. Each job starts at nonce 0 and counts up by one.
This is as good as any order, and it is the simplest.
