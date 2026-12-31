;; $f leaves two try regions, one inside of the other, and throws. Its caller waits for that: 42.
;; wasm3 without ../../patches/20-regions.patch: 99, the handler of $f, although nobody is in its regions any more
(module
  (import "wasi_snapshot_preview1" "proc_exit" (func $exit (param i32)))
  (memory (export "memory") 1)
  (tag $t)
  (func $f
    (block $wrong
      (try_table (catch_all $wrong) (try_table (catch_all $wrong) (nop)))
      (throw $t))
    (call $exit (i32.const 99)))
  (func (export "_start")
    (block $right
      (try_table (catch_all $right) (call $f))
      (call $exit (i32.const 3)))
    (call $exit (i32.const 42))))
