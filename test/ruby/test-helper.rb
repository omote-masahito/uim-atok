# Copyright (c) 2026 Masahito Omote
# SPDX-License-Identifier: BSD-3-Clause
# See the file LICENSE.

# The helpers themselves.  Their own part (HelperRelayTest) needs no ATOK X3;
# DirectHelperATOKTest runs ATOK in an engine of its own, with new user data.
require_relative "uim-atok-test-utils"

module HelperTestCase
  def setup
    @sandbox = UimAtokTest::Sandbox.new
    @helpers = []
  end

  def teardown
    @helpers.each(&:close)
    @sandbox.cleanup
  end

  def helper_path(kind)
    path = UimAtokTest.find_helper(kind)
    omit("no uim-atok-helper-#{kind} (make -C helper-#{kind})") unless path
    path
  end

  def run_helper(path, *args)
    helper = UimAtokTest::Helper.new(@sandbox.env, path, *args)
    @helpers << helper
    helper
  end

  def assert_error(code, resp)
    assert_equal(code, resp[:code], resp.inspect)
    assert_kind_of(String, resp[:error])
  end
end

class HelperRelayTest < Test::Unit::TestCase
  include HelperTestCase

  # a direct helper whose engine has no language engine to load
  def direct(*args)
    run_helper(helper_path("direct"), *@sandbox.helper_args, "--le", "/nonexistent/le.so", *args)
  end

  def test_direct_hello
    hello = direct.ask("hello")
    assert_true(hello[:"uim-atok-helper"])
    assert_equal(:direct, hello[:engine])
    assert_match(/\A\d+\.\d+\.\d+\z/, hello[:version])
    assert_include(%i[full fs none], hello[:sandbox])
    assert_true(hello[:"aux-relay"])
    assert_true(hello[:spot])
  end

  def test_direct_no_sandbox
    assert_equal(:off, direct("--no-sandbox").ask("hello")[:sandbox])
  end

  def test_direct_without_a_language_engine
    helper = direct
    assert_error(:failure, helper.ask("new"))
    assert_true(helper.ask("hello")[:"uim-atok-helper"], "the engine goes on")
  end

  def test_direct_bad_requests
    helper = direct
    assert_error(:"invalid-context", helper.ask("key 1 65 97 0"))
    assert_error(:"invalid-context", helper.ask("key"))
    assert_error(:"invalid-context", helper.ask("free -1"))
    assert_error(:"invalid-context", helper.ask("nonsense 99999999999999999999"))
  end

  # one answer for each line, whatever its length
  def test_direct_long_requests
    helper = direct
    [1022, 1023, 1024, 5000].each do |size|
      resp = helper.ask("x" * size)
      assert_not_nil(resp[:error], "#{size} bytes")
      assert_true(helper.ask("hello")[:"uim-atok-helper"], "after #{size} bytes")
    end
  end

  def test_direct_requests_in_one_write
    helper = direct
    helper.write("hello\nfree 1\n\nhello\n")
    answers = Array.new(3) {UimAtokTest.alist_to_h(UimAtokTest::SExpReader.read(helper.read_line))}
    assert_equal([true, nil, true], answers.map {|a| a[:"uim-atok-helper"]})
  end

  def test_direct_one_engine_for_two_helpers
    2.times {direct.ask("hello")}
    assert_equal(1, @sandbox.engine_pids.size)
  end

  # it would take the socket away from the clients of the first
  def test_direct_an_engine_with_other_data
    first = direct
    first.ask("hello")
    pids = @sandbox.engine_pids
    out, status = Open3.capture2e(@sandbox.env, helper_path("direct"), "--engine", "--idle", "1",
                                  "--data-dir", File.join(@sandbox.dir, "other"),
                                  "--runtime-dir", @sandbox.engine_dir)
    assert_false(status.success?, out)
    assert_equal(pids, @sandbox.engine_pids)
    assert_true(direct.ask("hello")[:"uim-atok-helper"], "the first one can still be reached")
    assert_equal(pids, @sandbox.engine_pids)
  end

  def test_direct_the_engine_was_killed
    helper = direct
    helper.ask("hello")
    pid = @sandbox.engine_pids.first
    Process.kill(:KILL, pid)
    assert_error(:"lost-connection", helper.ask("key 1 65 97 0"))
    assert_true(helper.ask("hello")[:"uim-atok-helper"])
    assert_not_equal([pid], @sandbox.engine_pids)
  end

  def test_direct_the_idle_engine_leaves
    helper = direct
    helper.ask("hello")
    assert_equal(1, @sandbox.engine_pids.size)
    assert_true(helper.close.success?)
    Timeout.timeout(20) {sleep 0.2 until @sandbox.engine_pids.empty?}
  end

  def test_direct_runtime_directory_open_to_others
    File.chmod(0755, @sandbox.engine_dir)
    helper = direct
    hello = helper.ask("hello")
    assert_equal(:unknown, hello[:sandbox])
    # atok.scm asks once: what a later engine can do is said now
    assert_true(hello[:"aux-relay"])
    assert_true(hello[:spot])
    assert_error(:"no-server", helper.ask("new"))
    assert_empty(@sandbox.engine_pids)
  end

  def test_direct_quit
    helper = direct
    helper.write("quit\n")
    assert_true(helper.close.success?)
  end

  def test_iiimd_without_a_server
    helper = run_helper(helper_path("iiimd"), "--server", File.join(@sandbox.dir, "none"))
    hello = helper.ask("hello")
    assert_true(hello[:"uim-atok-helper"])
    assert_equal(:iiimd, hello[:engine])
    assert_error(:"no-server", helper.ask("new"))
    assert_error(:"invalid-context", helper.ask("key 1 65 97 0"))
    assert_true(helper.close.success?)
  end
end

class DirectHelperATOKTest < Test::Unit::TestCase
  include HelperTestCase

  def setup
    super
    omit("ATOK X3 is not installed") unless File.exist?(UimAtokTest::ATOK_LE)
    @helper = atok
  end

  def atok
    run_helper(helper_path("direct"), *@sandbox.helper_args)
  end

  def preedit(resp)
    resp[:preedit].map(&:cdr).join
  end

  def test_new_context
    resp = @helper.ask("new")
    assert_operator(resp[:id], :>, 0)
    assert_false(resp[:mode])
    assert_empty(resp[:preedit])
  end

  def test_type_convert_commit
    id = @helper.new_context
    assert_true(@helper.ask("on #{id}")[:mode])
    assert_equal("かんじ", preedit(@helper.type(id, "kanji")))
    converted = preedit(@helper.type(id, " "))
    assert_match(/\p{Han}/, converted)
    resp = @helper.type(id, "\n")
    assert_equal([converted], resp[:commit])
    assert_empty(resp[:preedit])
    assert_nil(@helper.ask("state #{id}")[:commit], "it is told once")
  end

  def test_candidates
    id = @helper.new_context
    @helper.ask("on #{id}")
    @helper.type(id, "kanji")
    resp = nil
    3.times do
      resp = @helper.type(id, " ")
      break if resp[:cand]
    end
    cand = UimAtokTest.alist_to_h(resp[:cand])
    assert_operator(cand[:items].size, :>, 1)
    assert_equal(cand[:items].size, cand[:labels].size)
    assert_equal(preedit(resp), cand[:items][cand[:cur]])
    picked = @helper.type(id, cand[:labels][1])
    assert_nil(picked[:cand])
    assert_equal(cand[:items][1], (picked[:commit] || []).join + preedit(picked))
  end

  def test_off
    id = @helper.new_context
    resp = @helper.type(id, "a")
    assert_false(resp[:consumed])
    @helper.ask("on #{id}")
    assert_true(@helper.type(id, "a")[:consumed])
    resp = @helper.ask("off #{id}")
    assert_false(resp[:mode])
    assert_empty(resp[:preedit])
  end

  def test_reset_drops_the_text
    id = @helper.new_context
    @helper.ask("on #{id}")
    @helper.type(id, "ka")
    resp = @helper.ask("reset #{id}")
    assert_empty(resp[:preedit])
    assert_nil(resp[:commit])
    assert_true(resp[:mode])
    assert_equal("き", preedit(@helper.type(id, "ki")))
  end

  def test_contexts_are_separate
    a, b = @helper.new_context, @helper.new_context
    [a, b].each {|id| @helper.ask("on #{id}")}
    @helper.type(a, "ka")
    @helper.type(b, "ki")
    assert_equal("か", preedit(@helper.ask("state #{a}")))
    assert_equal("き", preedit(@helper.ask("state #{b}")))
  end

  def test_a_context_is_the_helpers_own
    id = @helper.new_context
    other = atok
    assert_error(:"invalid-context", other.ask("state #{id}"))
    @helper.ask("free #{id}")
    assert_error(:"invalid-context", @helper.ask("state #{id}"))
    assert_operator(@helper.new_context, :>, id, "ids are not used again")
  end

  def test_unknown_request
    id = @helper.new_context
    assert_error(:failure, @helper.ask("nonsense #{id}"))
    assert_false(@helper.ask("state #{id}")[:mode])
  end

  # atok.scm, this helper and ATOK together
  def test_through_uim
    uim = UimAtokTest::UimSh.new(@sandbox, helper_path("direct"), @sandbox.helper_args)
    uim.eval("(begin (test-new-context 1) #t)")
    uim.press(" ", 1)
    uim.type("kanji ")
    uim.events
    uim.press(:return)
    assert_match(/\p{Han}/, uim.commits)
  ensure
    uim&.close
  end
end
