;; Calls itself without an end, through a reference: a trap, as with an ordinary call. wasm3 without ../../patches/30-stack.patch runs against the wall
(module
  (type $f (func))
  (memory (export "memory") 1)
  (elem declare func $again)
  (func $again (type $f) (call_ref $f (ref.func $again)))
  (func (export "_start") (call $again)))
