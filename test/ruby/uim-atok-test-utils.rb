# Copyright (c) 2026 Masahito Omote
# SPDX-License-Identifier: BSD-3-Clause
# See the file LICENSE.

# What the Ruby tests share: a reader for the helpers' S-expressions, a helper
# process, uim-sh as an inferior process, and an environment of their own.
require "fileutils"
require "open3"
require "shellwords"
require "test/unit"
require "timeout"
require "tmpdir"

module UimAtokTest
  TOP_DIR = File.expand_path("../..", __dir__)
  UIM_SH = ENV["UIM_SH"] || "uim-sh"
  FAKE_HELPER = File.join(__dir__, "fake-helper.rb")
  ATOK_LE = "/usr/lib/iiim/le/atokx3/atokx3.so"
  TIMEOUT = 30                          # the relay waits up to 10 s itself

  def self.find_helper(kind)
    given = ENV[kind == "iiimd" ? "UIM_ATOK_HELPER_IIIMD" : "UIM_ATOK_HELPER"]
    return File.expand_path(given) if given
    name = "uim-atok-helper-#{kind}"
    [File.join(TOP_DIR, "helper-#{kind}", name),
     File.join(TOP_DIR, "build", "out", name),
     "/usr/local/libexec/#{name}",
     "/usr/libexec/#{name}"].find {|path| File.executable?(path)}
  end

  # A reader for what the helpers and uim-sh write.  Lists become arrays,
  # (a . b) a Pair, symbols Symbols.
  Pair = Struct.new(:car, :cdr)

  class SExpReader
    class Error < StandardError; end
    TOKEN = /\s*(?:([()'])|"((?:[^"\\]|\\.)*)"|([^\s()'"]+))/m

    def self.read(str)
      reader = new(str)
      value = reader.read
      reader.finish
      value
    end

    def initialize(str)
      @str = str
      @tokens = []
      pos = 0
      until str[pos..].strip.empty?
        m = TOKEN.match(str, pos)
        raise Error, "bad token: #{str}" unless m && m.begin(0) == pos
        @tokens << (m[1] ? [:paren, m[1]] : m[2] ? [:string, unescape(m[2])] : [:atom, m[3]])
        pos = m.end(0)
      end
    end

    def finish
      raise Error, "trailing data: #{@str}" unless @tokens.empty?
    end

    def read
      type, value = @tokens.shift || raise(Error, "unexpected end: #{@str}")
      case type
      when :string then value
      when :atom then atom(value)
      else
        raise Error, "unexpected #{value}: #{@str}" unless value == "("
        read_list
      end
    end

    private

    def read_list
      list = []
      loop do
        case @tokens.first
        when nil then raise Error, "unexpected end: #{@str}"
        when [:paren, ")"]
          @tokens.shift
          return list
        when [:atom, "."]
          @tokens.shift
          cdr = read
          raise Error, "bad dotted pair: #{@str}" unless list.size == 1 && @tokens.shift == [:paren, ")"]
          return Pair.new(list[0], cdr)
        else
          list << read
        end
      end
    end

    def atom(str)
      case str
      when "#t" then true
      when "#f" then false
      when /\A[-+]?\d+\z/ then str.to_i
      else str.to_sym
      end
    end

    def unescape(str)
      str.gsub(/\\(.)/m) { {"n" => "\n", "t" => "\t", "r" => "\r"}[$1] || $1 }
    end
  end

  # ((key . value) (key value ...) ...) -> {key => value, key => [value, ...]}
  def self.alist_to_h(alist)
    alist.to_h {|e| e.is_a?(Pair) ? [e.car, e.cdr] : [e[0], e[1..]]}
  end

  # Directories of the test's own, and an environment that points there.
  class Sandbox
    attr_reader :dir, :runtime_dir, :data_dir

    def initialize
      # short: the path of a unix socket is to fit
      @dir = Dir.mktmpdir("uim-atok-test-")
      @runtime_dir = File.join(@dir, "rt")
      @data_dir = File.join(@dir, "data")
      Dir.mkdir(@runtime_dir, 0700)
      Dir.mkdir(File.join(@runtime_dir, "uim-atok"), 0700)
    end

    def env
      {
        "XDG_RUNTIME_DIR" => @runtime_dir,
        "XDG_DATA_HOME" => @data_dir,
        "UIM_ATOK_DATA" => nil,
        "UIM_ATOK_IIIMD" => nil,
        "DISPLAY" => nil,               # no palette
        "WAYLAND_DISPLAY" => nil,
        "LIBUIM_VANILLA" => "1",        # no ~/.uim
        "LIBUIM_USER_SCM_FILE" => nil,
        "UIM_ATOK_SRCDIR" => TOP_DIR,
      }
    end

    # options that keep a direct helper's engine here, and short-lived
    def helper_args
      ["--data-dir", @data_dir, "--runtime-dir", engine_dir, "--idle", "1"]
    end

    def engine_dir
      File.join(@runtime_dir, "uim-atok")
    end

    def engine_log
      Dir.glob(File.join(engine_dir, "engine.log*")).map {|f| File.read(f)}.join
    end

    def engine_pids
      Dir.glob("/proc/[0-9]*/cmdline").filter_map do |f|
        argv = File.read(f).split("\0")
        f[/\d+/].to_i if argv.include?("--engine") && argv.include?(engine_dir)
      rescue SystemCallError
        nil                             # it has just left
      end
    end

    # The engines of this sandbox only: they are told by their --runtime-dir.
    def cleanup
      %w[TERM KILL].each do |sig|
        engine_pids.each {|pid| Process.kill(sig, pid) rescue nil}
        50.times do
          break if engine_pids.empty?
          sleep 0.1
        end
      end
      FileUtils.rm_rf(@dir)
    end
  end

  # A helper process, driven as atok.scm does: a line each way.
  class Helper
    attr_reader :pid

    def initialize(env, *command)
      @in, @out, @wait = Open3.popen2(env, *command)
      @out.set_encoding("UTF-8")
      @pid = @wait.pid
    end

    def write(str)
      @in.write(str)
      @in.flush
    end

    def read_line
      line = Timeout.timeout(TIMEOUT) {@out.gets}
      raise "the helper is gone" unless line
      line
    end

    def ask(line)
      write(line + "\n")
      UimAtokTest.alist_to_h(SExpReader.read(read_line))
    end

    def new_context
      resp = ask("new")
      raise "new: #{resp}" unless resp[:id]
      resp[:id]
    end

    # Letters are typed as they are; \n is Enter, the rest printable keys.
    def type(id, str)
      str.each_char.map do |c|
        code = c =~ /[a-z]/ ? c.ord - 32 : c.ord
        ask("key #{id} #{code} #{c.ord} #{c =~ /[A-Z]/ ? 1 : 0}")
      end.last
    end

    # the exit status
    def close
      @in.close unless @in.closed?
      status = Timeout.timeout(TIMEOUT) {@wait.value}
      @out.close unless @out.closed?
      status
    end
  end

  # uim-sh as an inferior process, as uim's test/uim-test-utils-new.scm, with
  # atok.scm loaded and HELPER run by it.
  class UimSh
    class Error < StandardError; end

    def initialize(sandbox, helper, helper_args)
      env = sandbox.env.merge(
        "UIM_ATOK_TEST_HELPER" => helper,
        "UIM_ATOK_TEST_HELPER_ARGS" => UimAtokTest.to_scheme(helper_args))
      @in, @out, @wait = Open3.popen2(env, UIM_SH, "-b")
      @out.set_encoding("UTF-8")
      @serial = 0
      # what an error says is to come with the answers
      send_expression("(%%set-current-error-port! (current-output-port))")
      # not inside eval's guard: it defines
      utils = File.join(TOP_DIR, "test", "scheme", "atok-test-utils.scm")
      send_expression("(load #{UimAtokTest.to_scheme(utils)})")
      eval("#t")
    end

    # the value of EXPR, read.  Whatever else is printed is skipped.
    def eval(expr)
      @serial += 1
      send_expression(<<~SCHEME.tr("\n", " "))
        (let ((r (guard (err (#t (%%inspect-error err) (list '#{tag} 'error)))
                   (list '#{tag} 'ok #{expr}))))
          (newline) (write r) (newline))
      SCHEME
      noise = []
      Timeout.timeout(TIMEOUT) do
        while (line = @out.gets)
          if line.start_with?("(#{tag} ")
            _, status, value = SExpReader.read(line)
            raise Error, "#{expr}: #{noise.join}" unless status == :ok
            return value
          end
          noise << line
        end
      end
      raise Error, "uim-sh is gone (#{expr}): #{noise.join}"
    rescue Timeout::Error
      raise Error, "no answer to #{expr}: #{noise.join}"
    end

    # true if the key was consumed (false: the application gets it)
    def press(key, state = 0, uc: 1)
      key = key.ord if key.is_a?(String)
      key = "'#{key}" if key.is_a?(Symbol)
      eval("(key-press-handler #{uc} #{key} #{state})")
    end

    def type(str, uc: 1)
      str.each_char.map {|c| press(c, uc: uc)}
    end

    # what the bridge was asked since the last time: [[:commit, "..."], ...]
    def events
      eval("(test-take-events)")
    end

    def commits
      events.filter_map {|e| e[1] if e.is_a?(Array) && e[0] == :commit}.join
    end

    def close
      @in.close
      status = Timeout.timeout(TIMEOUT) {@wait.value}
      @out.close
      status
    end

    private

    def tag
      "answer-#{@serial}"
    end

    def send_expression(str)
      @in.puts(str)
      @in.flush
    end
  end

  def self.to_scheme(value)
    case value
    when String then '"' + value.gsub(/["\\]/) {"\\" + _1} + '"'
    when Array then "(" + value.map {|v| to_scheme(v)}.join(" ") + ")"
    else value.to_s
    end
  end

  # A test for each Scheme file.  They exit as uim's test2/ does: 0, 70 for a
  # failure, 77 to be skipped.
  def self.define_scheme_tests(files)
    return if files.empty?
    Class.new(Test::Unit::TestCase) do
      def self.name
        "SchemeTest"
      end

      files.each do |file|
        test(File.basename(file)) do
          sandbox = Sandbox.new
          begin
            out, status = Open3.capture2e(sandbox.env, UIM_SH, file)
          ensure
            sandbox.cleanup
          end
          out.force_encoding("UTF-8").scrub!
          omit(out) if status.exitstatus == 77
          assert(status.success?, out)
          # uim-sh also succeeds when a file ends before its report
          assert_match(/^OK: /, out)
        end
      end
    end
  end
end
