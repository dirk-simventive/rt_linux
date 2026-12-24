function [xyz,status,score,count] = cs20Step(depth,k,restart,gates) %#codegen
% Upright optical mm, columns T1:T4, udder, then candidate tips.
% TEMP gates = [oneSideFree shapeChecks midlineFilter], each 0 or 1.
persistent previous track persist
if isempty(previous) || restart
    previous = nan(240,320,'single');
    track = td_trackTeats();
    persist = td_candidatePersistence();
end
cam = struct('Fx',k(1),'Fy',k(2),'Cx',k(3),'Cy',k(4),'ImageSize',[240 320]);
stage = td_depthContours(depth,false);
z = stage.smooth;
regions = td_cleanLabels(td_depthRegions(z));
tips = td_regionTips(regions,z);
valid = td_validateTips(tips,regions,z,cam, ...
    struct('oneSideFree',gates(1),'shapeChecks',gates(2)));
centers = td_estimateTeatCenters(valid,regions,z,cam);
points = centers.tipBottomCenterCam(centers.tipBottomValid,:);
motion = td_udderOdometry(previous,z,track.positions,cam,119);
previous = z;
[points,persist] = td_candidatePersistence(persist,points,motion);
if gates(3)~=0  % below the midline only within 60 mm of a tracked teat
    points = points(td_candidateFilter(points,cam,track.positions),:);
end
eligible = td_identificationMask(points,cam);
[identified,score] = td_identifyTeats(points(eligible,:));
[pos,~,track,state] = td_trackTeats(track,points,identified,motion,true,true, ...
    false,zeros(0,6),false(0,1),cam);
[udder,u] = td_udderWindow(z,pos,cam);
status = [state u];
count = size(points,1);
assert(count<=64);
xyz = nan(3,69);
xyz(:,1:5) = [pos udder];
xyz(:,6:5+count) = points.';
end
