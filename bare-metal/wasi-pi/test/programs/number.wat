;; A number waits on the stack while a block gets the same one as its parameter, and uses it up. Afterwards it has to be what it was: 42.
;; wasm3 without ../../patches/10-number.patch: 33
(module
  (import "wasi_snapshot_preview1" "proc_exit" (func $exit (param i32)))
  (memory (export "memory") 1)
  (func $same (param i64) (result i64)
    local.get 0
    local.get 0
    loop (param i64)
      i64.const 1
      i64.gt_s
      if (result i64) i64.const 5 else i64.const 7 end
      drop
    end)
  (func (export "_start")
    (call $exit (select (i32.const 42) (i32.const 33) (i64.eq (call $same (i64.const 1234)) (i64.const 1234))))))
