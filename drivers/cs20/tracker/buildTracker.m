function buildTracker
% Run from rt_linux with the sibling model checkout.
oldPath = path;
restore = onCleanup(@()path(oldPath));
addpath('../simulink-robot-models/models/detection');
cfg = coder.config('lib');
cfg.TargetLang = 'C++';
cfg.EnableDynamicMemoryAllocation = false;
cfg.EnableOpenMP = false;
cfg.GenerateReport = false;
out = fullfile(pwd,'.local','cs20','tracker');
codegen('-config',cfg,'cs20Step','-args',{zeros(240,320,'single'),zeros(1,4),true,zeros(1,3)},'-d',out);
% Without dynamic memory every array has a static bound; fail if any
% heap-allocated array type or allocation call appears anyway.
files = [dir(fullfile(out,'*.cpp')); dir(fullfile(out,'*.h'))];
for f = files.'
    text = fileread(fullfile(f.folder,f.name));
    hit = regexp(text,'emxArray|coder::array<|\<malloc\(|\<calloc\(|\<realloc\(|\<new\s+\w+\s*\[','match','once');
    assert(isempty(hit),'Dynamic memory in generated %s: %s',f.name,hit);
end
fprintf('Generated %d files without dynamic memory.\n',numel(files));
end
