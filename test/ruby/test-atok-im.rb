# Copyright (c) 2026 Masahito Omote
# SPDX-License-Identifier: BSD-3-Clause
# See the file LICENSE.

# atok.scm in uim-sh with a real helper process (fake-helper.rb, no ATOK): the
# pipe, the start and the end of the helper, and whole key sequences.
require_relative "uim-atok-test-utils"

class AtokIMTest < Test::Unit::TestCase
  SHIFT = 1

  def setup
    @sandbox = UimAtokTest::Sandbox.new
    @log = File.join(@sandbox.dir, "requests")
  end

  def teardown
    @uim&.close
    @sandbox.cleanup
  end

  def start(*helper_args, helper: UimAtokTest::FAKE_HELPER)
    @uim = UimAtokTest::UimSh.new(@sandbox, helper, ["--log", @log, *helper_args])
    @uim.eval("(begin (test-new-context 1) #t)")
  end

  # the requests since the last call
  def requests
    lines = File.exist?(@log) ? File.readlines(@log, chomp: true) : []
    fresh = lines[(@seen || 0)..]
    @seen = lines.size
    fresh
  end

  def verbs
    requests.map {|r| r.split.first}
  end

  def turn_on
    assert_true(@uim.press(" ", SHIFT))
    assert_true(@uim.eval("(atok-context-on (im-retrieve-context 1))"))
  end

  def test_the_helper_starts_with_the_first_use
    start
    assert_false(@uim.press("a"))
    assert_empty(requests)
    turn_on
    assert_equal(%w[start hello new on], verbs)
  end

  def test_type_convert_commit
    start
    turn_on
    @uim.events
    assert_equal([true] * 5, @uim.type("kanji"))
    underline, cursor, reverse = %w[underline cursor reverse].map {|a| @uim.eval("preedit-#{a}")}
    pair = UimAtokTest::Pair
    assert_equal([:preedit, pair.new(underline, "kanji"), pair.new(cursor, "")], @uim.events.last)

    assert_true(@uim.press(" "))
    assert_equal([[:preedit, pair.new(reverse | cursor, "KANJI-1")], [:"cand-activate", 3, 3], [:"cand-select", 0]],
                 @uim.events)
    assert_equal(["KANJI-3", "0", ""], @uim.eval("(get-candidate 1 2 0)").first(3))
    @uim.press(" ")
    assert_equal([:"cand-select", 1], @uim.events.last)
    assert_true(@uim.press(:return))
    assert_equal([[:"cand-deactivate"], [:commit, "KANJI-2"], [:preedit]], @uim.events)
    assert_false(@uim.press(:return), "Enter with nothing composed is the application's")
  end

  def test_pick_a_candidate_with_the_mouse
    start
    turn_on
    @uim.type("ab ")
    @uim.events
    @uim.eval("(begin (set-candidate-index 1 2) #t)")
    assert_equal("AB-3", @uim.commits)
  end

  def test_turning_off_keeps_the_text
    start
    turn_on
    @uim.type("ab")
    @uim.press(:"zenkaku-hankaku")
    assert_equal("ab", @uim.commits)
    assert_false(@uim.press("a"))
  end

  def test_the_status_comes_through_the_pipe
    start
    turn_on
    @uim.type("a")
    assert_equal("あ連", @uim.eval("(atok-context-status (im-retrieve-context 1))"))
  end

  def test_contexts_are_separate
    start
    turn_on
    @uim.eval("(begin (test-new-context 2) #t)")
    @uim.press(" ", SHIFT, uc: 2)
    @uim.type("ab", uc: 1)
    @uim.type("cd", uc: 2)
    @uim.events
    @uim.press(:return, uc: 1)
    assert_equal("ab", @uim.commits)
    @uim.press(:return, uc: 2)
    assert_equal("cd", @uim.commits)
    assert_equal(1, requests.grep(/\Astart/).size, "one helper for all")
  end

  def test_a_context_is_freed
    start
    turn_on
    requests
    @uim.eval("(begin (atok-release-handler (im-retrieve-context 1)) #t)")
    assert_equal(["free 101"], requests)
  end

  def test_the_engine_forgot_the_contexts
    start
    turn_on
    @uim.type("ab")
    @uim.events
    requests
    @uim.press(:F2)
    assert_equal(%w[key new on key], verbs)
    # F2 is sent again, and the fake forgets again: that is told
    assert_equal([[:preedit], [:info, "uim-atok: invalid context id"]], @uim.events)
    assert_true(@uim.press("c"), "and it goes on")
    @uim.press(:return)
    assert_equal("c", @uim.commits)
  end

  def test_the_helper_leaves_during_a_request
    start
    turn_on
    @uim.type("ab")
    @uim.events
    assert_false(@uim.press(:F1))
    assert_equal([[:fatal, "uim-atok: uim-atok-helper is gone"], [:preedit]], @uim.events)
    requests
    assert_true(@uim.press("c"))
    assert_equal(%w[start hello new on key], verbs)
  end

  # Writing to its pipe would raise SIGPIPE, which kills the application.
  def test_the_helper_was_killed_between_requests
    start
    turn_on
    pid = requests.first[/\Astart (\d+)/, 1].to_i
    Process.kill(:KILL, pid)
    wait_until {!alive?(pid)}
    assert_false(@uim.press("a"))
    assert_true(@uim.press("b"), "started again, and still on")
    @uim.press(:return)
    assert_equal("b", @uim.commits)
  end

  def test_an_answer_that_cannot_be_read
    start
    turn_on
    assert_false(@uim.press(:F3))
    assert_true(@uim.press("a"), "with a new helper")
  end

  def test_no_helper
    start(helper: "/nonexistent/helper")
    @uim.press(" ", SHIFT)
    assert_include(@uim.events, [:fatal, "uim-atok: cannot start /nonexistent/helper"])
    assert_false(@uim.press("a"), "the application still gets its keys")
    assert_empty(@uim.events, "told once")
  end

  def test_a_helper_that_refuses_hello
    start("--no-hello")
    @uim.press(" ", SHIFT)
    assert_equal([[:info, "uim-atok: no hello"],
                  [:fatal, "uim-atok: cannot start #{UimAtokTest::FAKE_HELPER}"]], @uim.events)
    @uim.press("a")
    assert_equal(1, requests.grep(/\Astart/).size, "not tried on every key")
  end

  def test_without_a_sandbox
    start("--sandbox", "none")
    turn_on
    assert_equal([[:info, "uim-atok: running without a sandbox (no Landlock)"]], @uim.events)
  end

  private

  # A zombie (uim-sh does not wait for it) has closed its pipe.
  def alive?(pid)
    !File.read("/proc/#{pid}/stat").match?(/\) Z /)
  rescue SystemCallError
    false
  end

  def wait_until
    100.times {return if yield; sleep 0.05}
    flunk("timed out")
  end
end
