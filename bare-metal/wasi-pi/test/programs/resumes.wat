;; A continuation that begins a new one, without an end: a trap. wasm3 without ../../patches/30-stack.patch runs against the wall
(module
  (type $f (func))
  (type $c (cont $f))
  (memory (export "memory") 1)
  (elem declare func $again)
  (func $again (type $f) (resume $c (cont.new $c (ref.func $again))))
  (func (export "_start") (call $again)))
