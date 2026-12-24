function [xyz,status,score,count] = cs20Step(depth,k,restart) %#codegen
% Upright optical mm, columns T1:T4, udder, then candidate tips.
persistent previous track persist
if isempty(previous) || restart
    previous = nan(240,320,'single');
    track = struct('positions',nan(3,4),'shape',nan(3,4),'age',0);
    persist = td_candidatePersistence();
end
cam = struct('Fx',k(1),'Fy',k(2),'Cx',k(3),'Cy',k(4),'ImageSize',[240 320]);
stage = td_depthContours(depth,false);
z = stage.smooth;
regions = td_cleanLabels(td_depthRegions(z));
tips = td_regionTips(regions,z);
valid = td_validateTips(tips,regions,z,cam);
centers = td_estimateTeatCenters(valid,regions,z,cam);
points = centers.tipBottomCenterCam(centers.tipBottomValid,:);
motion = td_udderOdometry(previous,z,track.positions,cam,119);
previous = z;
[points,persist] = td_candidatePersistence(persist,points,motion);
points = points(td_candidateFilter(points,cam,track.positions),:);
eligible = td_identificationMask(points,cam);
[identified,score] = td_identifyTeats(points(eligible,:));
[pos,~,track,state] = td_trackTeats(track,points,identified,motion,true,true);
[udder,u] = td_udderWindow(z,pos,cam);
status = [state u];
count = size(points,1);
assert(count<=64);
xyz = nan(3,69);
xyz(:,1:5) = [pos udder];
xyz(:,6:5+count) = points.';
end
