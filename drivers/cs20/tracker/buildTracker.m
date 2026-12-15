function buildTracker
% Run from rt_linux with the sibling model checkout.
oldPath = path;
restore = onCleanup(@()path(oldPath));
addpath('../simulink-robot-models/models/detection');
folder = fullfile(pwd,".local","cs20","tracker","bounded");
if ~isfolder(folder), mkdir(folder); end
% Bound only the generated copy. The detector already truncates to
% MaxCandidates and each region spans at most one frame width.
source = fileread("../simulink-robot-models/models/detection/td_regionTips.m");
assert(count(string(source),"[Inf ")==2 && contains(source,'MaxCandidates = 64;') ...
    && contains(source,'bottom = nan(1,u1-u0+1);'), ...
    'Review td_regionTips bounds before regenerating.');
source = replace(string(source),"[Inf ","[MaxCandidates ");
source = replace(source,"bottom = nan(1,u1-u0+1);","width = u1-u0+1; assert(width<=320); bottom = nan(1,width);");
writelines(source,fullfile(folder,"td_regionTips.m"));
addpath(folder);
cfg = coder.config('lib');
cfg.TargetLang = 'C++';
cfg.EnableDynamicMemoryAllocation = false;
cfg.EnableOpenMP = false;
cfg.GenerateReport = false;
codegen('-config',cfg,'cs20Step','-args',{zeros(240,320,'single'),zeros(1,4),true}, ...
    '-d',fullfile(pwd,'.local','cs20','tracker'));
end
