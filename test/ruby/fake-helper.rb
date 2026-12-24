#!/usr/bin/env ruby
# Copyright (c) 2026 Masahito Omote
# SPDX-License-Identifier: BSD-3-Clause
# See the file LICENSE.

# A helper that needs no ATOK: it speaks the helper protocol (the header
# comment of helper-direct/uim-atok-helper.c) and "converts" in the simplest
# way.  For test-atok-im.rb.
#
#   letters   are composed as they are
#   Space     converts to the candidates KANJI-1, KANJI-2, KANJI-3 of the text
#   1 2 0     (while converting) commit the candidate with that label
#   Enter     commits    BackSpace deletes    Escape drops it all
#
#   --log FILE       each request, after "start PID"
#   --sandbox LEVEL  what hello says (full)
#   --no-hello       hello is an error
#   F1               leaves without an answer
#   F2               forgets every context, as an engine that was restarted
#   F3               answers something that is no S-expression
STDOUT.sync = true
options = ARGV.each_with_index.to_h {|arg, i| [arg, ARGV[i + 1]]}
log = options["--log"] && File.open(options["--log"], "a").tap {|f| f.sync = true}
log&.puts("start #{$$}")

Context = Struct.new(:on, :text, :cands, :cur)
contexts = {}
next_id = 100

def quote(str)
  '"' + str.gsub(/["\\]/) {"\\" + _1} + '"'
end

def state(context, consumed: true, commit: nil)
  parts = ["(consumed . #{consumed ? "#t" : "#f"})", "(mode . #{context.on ? "#t" : "#f"})"]
  parts << "(commit #{quote(commit)})" if commit
  if context.cands
    parts << "(preedit (1 . #{quote(context.cands[context.cur])}))"
    parts << "(cand (cur . #{context.cur}) (items #{context.cands.map {|c| quote(c)}.join(" ")})" \
             " (labels \"1\" \"2\" \"0\"))"
  elsif context.text.empty?
    parts << "(preedit)"
  else
    parts << "(preedit (2 . #{quote(context.text)}) (-1 . \"\"))"
  end
  parts << '(caret . 0)' << '(status . "あ連")' << '(status-head . "あ")'
  "(#{parts.join(" ")})"
end

def finish(context, text = nil)
  context.text = +""
  context.cands = nil
  state(context, commit: text)
end

def key(context, code, char, _modifier)
  return state(context, consumed: false) unless context.on
  converting = context.cands
  current = converting ? context.cands[context.cur] : context.text
  if converting && (i = [49, 50, 48].index(code))
    finish(context, context.cands[i])
  elsif char >= 97 && char <= 122
    commit = converting && current
    finish(context) if converting
    context.text << char.chr
    state(context, commit: commit || nil)
  elsif context.text.empty?
    state(context, consumed: false)
  elsif code == 32
    context.cands ||= (1..3).map {|i| "#{context.text.upcase}-#{i}"}
    context.cur = converting ? (context.cur + 1) % 3 : 0
    state(context)
  elsif code == 10
    finish(context, current)
  elsif code == 8
    converting ? context.cands = nil : context.text.chop!
    state(context)
  elsif code == 27
    finish(context)
  else
    state(context)
  end
end

while (line = STDIN.gets)
  log&.puts(line)
  verb, id, *args = line.split
  id = id.to_i
  args = args.map(&:to_i)
  context = contexts[id]
  answer =
    case verb
    when "hello"
      if ARGV.include?("--no-hello")
        '((error . "no hello") (code . failure))'
      else
        "((uim-atok-helper . #t) (version . \"test\") (sandbox . #{options["--sandbox"] || "full"}))"
      end
    when "new"
      contexts[next_id += 1] = Context.new(false, +"")
      "((id . #{next_id}) (consumed . #t) (mode . #f) (preedit))"
    else
      if verb == "key"
        exit if args[0] == 112
        contexts.clear if args[0] == 113
      end
      if !contexts[id]
        "((error . \"invalid context id\") (code . invalid-context))"
      elsif verb == "key" && args[0] == 114
        "((oops"
      else
        case verb
        when "free"
          contexts.delete(id)
          "((ok . #t))"
        when "on", "off"
          context.on = verb == "on"
          finish(context)
        when "key" then key(context, *args)
        when "reset" then finish(context)
        when "focus", "unfocus", "poll", "state" then state(context)
        else '((error . "unknown request") (code . failure))'
        end
      end
    end
  puts(answer)
end
