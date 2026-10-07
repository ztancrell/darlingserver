#!/usr/bin/env ruby
require 'tmpdir'
require 'open3'
root=File.expand_path('..',__dir__)
source=if ARGV[0]
 output,status=Open3.capture2('git','-C',root,'show',"#{ARGV[0]}:duct-tape/src/thread.c")
 abort 'cannot read baseline' unless status.success?
 output
else
 File.read(File.join(root,'duct-tape/src/thread.c'))
end
block=source[/wait_result_t thread_block_parameter\(.*?^\};/m] or abort 'block missing'
unblock=source[/boolean_t thread_unblock\(.*?^\};/m] or abort 'unblock missing'
Dir.mktmpdir('wait-suspend-') do |dir|
 path=File.join(dir,'probe.c'); binary=File.join(dir,'probe')
 File.write(path,File.read(File.join(__dir__,'wait-suspend.c'))+"\n"+block+"\n"+unblock)
 %w[-O0 -O2].each do |opt|
  abort 'compile failed' unless system(ENV.fetch('CC','clang'),'-std=c11',opt,'-g','-fsanitize=address,undefined','-pthread',path,'-o',binary)
  abort 'regression failed' unless system(binary,rlimit_core:0)
 end
end
