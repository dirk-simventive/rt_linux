function referenceReplay(folder,out)
% Interpreted replay with the UI's uncapped stage outputs and tracking state.
addpath('../simulink-robot-models/models/detection');
settings = readlines(fullfile(folder,'camera.txt'));
get = @(key) str2double(extractAfter(settings(startsWith(settings,key)),key));
cam = struct('Fx',get("fx="),'Fy',get("fy="),'Cx',get("cx="), ...
    'Cy',get("cy="),'ImageSize',[240 320]);
rotate = ~any(settings=="tracker_rotation_deg=0");
mask = any(settings=="tracker_mask_mm=180 1500");
singleCamera = any(settings=="cs20_frequency=single") || ...
    (~any(startsWith(settings,"cs20_frequency=")) && strcmp(getenv('CS20_REPLAY_SINGLE'),'1'));
if rotate
    cam.Cx = 321-cam.Cx;
    cam.Cy = 241-cam.Cy;
end
f = fopen(fullfile(folder,'depth.u16le'),'r','ieee-le');
cleanup = onCleanup(@()fclose(f));
% TEMP gates [oneSideFree shapeChecks midlineFilter] from CS20_GATES, e.g. 111.
gates = [1 1 1];
spec = getenv('CS20_GATES');
for i = 1:min(3,strlength(spec)), gates(i) = spec(i)=='1'; end
% Same start state and calls as cs20Step.
state = td_trackTeats();
previous = nan(240,320,'single');
persist = td_candidatePersistence();
positions = nan(3,4);
rows = [];
while true
    raw = fread(f,[320 240],'*uint16');
    if isempty(raw), break, end
    depth = single(raw.');
    if rotate, depth = rot90(depth,2); end
    if mask, depth(depth<180 | depth>1500) = 0; end
    if singleCamera
        padded = padarray(depth,[2 2],'replicate');
        filtered = medfilt2(padded,[5 5]);
        filtered = filtered(3:end-2,3:end-2);
        far = depth>900 & filtered>900;
        depth(far) = filtered(far);
    end
    depth(depth<=1) = NaN;
    stage = td_depthContours(depth);
    z = stage.smooth;
    regions = td_cleanLabels(td_depthRegions(z));
    tips = td_regionTips(regions,z);
    validation = td_validateTips(tips,regions,z,cam, ...
        struct('oneSideFree',gates(1),'shapeChecks',gates(2)));
    centers = td_estimateTeatCenters(validation,regions,z,cam);
    candidates = centers.tipBottomCenterCam(centers.tipBottomValid,:);
    motion = td_udderOdometry(previous,z,state.positions,cam,119);
    previous = z;
    [candidates,persist] = td_candidatePersistence(persist,candidates,motion);
    if gates(3)~=0
        candidates = candidates(td_candidateFilter(candidates,cam,state.positions),:);
    end
    eligible = td_identificationMask(candidates,cam);
    [identified,score] = td_identifyTeats(candidates(eligible,:));
    [positions,~,state,flags] = td_trackTeats(state,candidates,identified,motion,true,true, ...
        false,zeros(0,6),false(0,1),cam);
    [udder,u] = td_udderWindow(z,positions,cam);
    xyz = nan(3,69);
    xyz(:,1:5+size(candidates,1)) = [positions udder candidates.'];
    rows(end+1,:) = [double([flags u]) double(score) size(candidates,1) xyz(:).']; %#ok<AGROW>
end
writematrix(rows,out);
end
