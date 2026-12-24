# 今後の課題（TODO）

未検討・未実装の項目だけを書きます。検討が済んだものは、直したかどうかにかかわらず消します。

- [ ] **`/opt/uim-196` の uim（`uim-patch/`）に libuim で直接つなぐと落ちる**
  - `test/uimtest` をこの uim で動かすと、`uim_init()` の中で SIGSEGV になる（Debian の uim 1.9.6 では動く）。
  - 落ちる場所は uim の `sigscheme/src/module-sscm-ext.c:264`（`make_loaded_str`、`predicates` の `require` 中）で、
    `atok.scm` を読む前。`LIBUIM_VANILLA=1` でも同じ。同じ uim の `uim-sh` では、`test/run-test.rb` がすべて通る。
  - 原因と、GTK 3 の入力モジュールへの影響は未調査。
