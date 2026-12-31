;; Two memories, and WASI has to read in the one that is called "memory", the second
(module
  (import "wasi_snapshot_preview1" "fd_write" (func $write (param i32 i32 i32 i32) (result i32)))
  (memory $first 1)
  (memory $second (export "memory") 1)
  (data (memory $first) (i32.const 0) "\10\00\00\00\06\00\00\00") (data (memory $first) (i32.const 16) "first\n")
  (data (memory $second) (i32.const 0) "\10\00\00\00\07\00\00\00") (data (memory $second) (i32.const 16) "second\n")
  (func (export "_start") (drop (call $write (i32.const 1) (i32.const 0) (i32.const 1) (i32.const 32)))))
