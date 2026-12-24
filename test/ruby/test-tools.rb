# Copyright (c) 2026 Masahito Omote
# SPDX-License-Identifier: BSD-3-Clause
# See the file LICENSE.

# The shell scripts of tools/, as far as they can be tried without root and
# without ATOK X3.
require_relative "uim-atok-test-utils"

class ToolTestCase < Test::Unit::TestCase
  TOOLS = File.join(UimAtokTest::TOP_DIR, "tools")

  def setup
    @dir = Dir.mktmpdir("uim-atok-test-")
  end

  def teardown
    FileUtils.rm_rf(@dir)
  end

  def write_program(name, body)
    path = File.join(@dir, name)
    File.write(path, "#!/bin/sh\n" + body)
    File.chmod(0755, path)
    path
  end
end

# uim-atok-tool with programs that only say how they were run
class UimAtokToolTest < ToolTestCase
  def setup
    super
    say = %q(for a in "$@"; do printf '<%s>' "$a"; done)
    write_program("uim-atok-helper-direct", "{ printf 'helper:'; #{say}; echo; } >&2\necho /rt/iiimp\n")
    write_program("uim-atok-aux", "{ printf 'aux:'; #{say}; echo; } >&2\n")
  end

  def tool(*args, env: {})
    env = {"UIM_ATOK_LIBEXEC" => @dir, "DISPLAY" => ":0", "HOME" => @dir, "UIM_ATOK_IIIMD" => nil,
           "UIM_ATOK_TOOL_VERBOSE" => nil, "LD_PRELOAD" => nil}.merge(env)
    out, status = Open3.capture2e(env, File.join(TOOLS, "uim-atok-tool"), "--gtk-fix", "off", *args)
    [out, status]
  end

  def test_direct
    out, = tool("--backend", "direct", "property")
    assert_equal("helper:<--start-engine>\naux:<--no-spool><--server></rt/iiimp><property>\n", out)
  end

  def test_direct_with_the_helpers_options
    out, = tool("--backend", "direct", "property", "--",
                "--data-dir", "/a b", "--require-sandbox", "--runtime-dir", "/r t")
    assert_equal("helper:<--start-engine><--data-dir></a b><--require-sandbox><--runtime-dir></r t>\n" \
                 "aux:<--runtime-dir></r t><--no-spool><--server></rt/iiimp><property>\n", out)
  end

  def test_iiimd
    assert_equal("aux:<regword>\n", tool("--backend", "iiimd", "regword").first)
    out, = tool("--backend", "iiimd", "regword", "--", "--allow-tcp", "--server", @dir,
                env: {"UIM_ATOK_IIIMD" => "/elsewhere"})
    assert_equal("aux:<--allow-tcp><--server><#{@dir},9010><regword>\n", out)
  end

  def test_the_value_of_an_option_is_not_an_option
    out, = tool("--backend", "iiimd", "regword", "--", "--data-dir", "--allow-tcp")
    assert_equal("aux:<regword>\n", out)
  end

  def test_usage
    out, status = tool
    assert_equal(2, status.exitstatus)
    assert_include(out, "HELPER-OPTION")
    assert_include(out, "palette      ATOK's palette")
  end
end

# what atokx3-media.sh lets install-system.sh unpack over /
class MediaTarballTest < ToolTestCase
  def check(*tar_args)
    tar = File.join(@dir, "t.tar.gz")
    tree = File.join(@dir, "tree")
    FileUtils.mkdir_p(tree)
    yield(tree) if block_given?
    system("tar", "czf", tar, "-C", tree, *tar_args, err: File::NULL) or flunk("tar")
    Open3.capture2e("sh", "-c", '. "$1"; check_tarball "$2"', "sh", File.join(TOOLS, "atokx3-media.sh"), tar)
  end

  def put(tree, path)
    FileUtils.mkdir_p(File.dirname(File.join(tree, path)))
    File.write(File.join(tree, path), "x")
  end

  def assert_refused(why, result)
    out, status = result
    assert_false(status.success?, out)
    assert_match(why, out)
  end

  def test_as_on_the_media
    out, status = check(".") do |t|
      %w[opt/atokx3/bin/x etc/opt/atokx3/y usr/bin/iiimd usr/lib/libiiimp.so.1.0.0 var/log/iiim/z].each {|f| put(t, f)}
      File.symlink("libiiimp.so.1.0.0", File.join(t, "usr/lib/libiiimp.so.1"))
    end
    assert_true(status.success?, out)
    assert_match(/top level: +etc opt usr var/, out)
  end

  def test_other_files
    assert_refused(%r{etc/cron.d/x}, check(".") {|t| put(t, "opt/atokx3/a"); put(t, "etc/cron.d/x")})
    assert_refused(%r{usr/bin/sudo}, check("usr") {|t| put(t, "usr/bin/sudo")})
  end

  def test_absolute_paths
    assert_refused(/not ATOK X3's/, check("--transform=s|^opt|/opt|", "-P", "opt") {|t| put(t, "opt/atokx3/a")})
  end

  def test_parent_directory
    assert_refused(/'\.\.'/, check("--transform=s|^opt/atokx3|opt/atokx3/..|", "-P", "opt/atokx3") {|t| put(t, "opt/atokx3/a")})
  end

  def test_links
    %w[/etc ../../etc .. sub/x].each do |target|
      assert_refused(/a link/, check("opt") do |t|
        FileUtils.rm_rf(File.join(t, "opt"))
        FileUtils.mkdir_p(File.join(t, "opt/atokx3"))
        File.symlink(target, File.join(t, "opt/atokx3/lib"))
      end)
    end
    FileUtils.rm_rf(File.join(@dir, "tree"))
    assert_refused(/a link/, check("opt") do |t|
      put(t, "opt/atokx3/a")
      File.link(File.join(t, "opt/atokx3/a"), File.join(t, "opt/atokx3/b"))
    end)
  end

  def test_not_a_tarball
    file = File.join(@dir, "x.tar.gz")
    File.write(file, "x")
    assert_refused(/cannot read/, Open3.capture2e("sh", "-c", '. "$1"; check_tarball "$2"', "sh",
                                                  File.join(TOOLS, "atokx3-media.sh"), file))
  end
end
