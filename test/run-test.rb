#!/usr/bin/env ruby
# Copyright (c) 2026 Masahito Omote
# SPDX-License-Identifier: BSD-3-Clause
# See the file LICENSE.

# Runs all the tests, or the files given (as uim's test/run-test.scm):
#
#   test/run-test.rb                                 everything
#   test/run-test.rb test/scheme/test-atok-key.scm   some files (.scm or .rb)
#   test/run-test.rb -- -v -n /iiimd/                options for test-unit
#
# test/scheme/  unit tests of scm/atok.scm, in uim-sh with SigScheme's
#               unittest library (as uim's test2/)
# test/ruby/    test-unit: atok.scm in uim-sh with a helper process, and the
#               helpers themselves, and tools/.  What needs ATOK X3 is omitted
#               without it.
#
# The user's engine, settings and learning data are not touched.
#
# Environment:
#   UIM_SH                 uim-sh to use (e.g. /opt/uim-196/bin/uim-sh)
#   UIM_ATOK_HELPER        the direct helper (default: the one built in
#                          helper-direct/ or build/out/, else the installed one)
#   UIM_ATOK_HELPER_IIIMD  the iiimd helper, likewise
require "test/unit"

Test::Unit::AutoRunner.need_auto_run = false

separator = ARGV.index("--") || ARGV.size
files = ARGV[0...separator]
options = ARGV[(separator + 1)..] || []
files = Dir.glob(File.join(__dir__, "{scheme,ruby}", "test-*.{scm,rb}")).sort if files.empty?

require_relative "ruby/uim-atok-test-utils"
schemes, rubies = files.map {|f| File.expand_path(f)}.partition {|f| f.end_with?(".scm")}
UimAtokTest.define_scheme_tests(schemes)
rubies.each {|f| require f}
%w[direct iiimd].each {|kind| puts "#{kind} helper: #{UimAtokTest.find_helper(kind) || "none"}"} unless rubies.empty?
exit Test::Unit::AutoRunner.run(false, nil, options)
