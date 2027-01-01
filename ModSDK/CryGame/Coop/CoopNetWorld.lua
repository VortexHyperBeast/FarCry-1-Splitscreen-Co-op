-- Online co-op: the level's world and story on every PC (CoopNetWorld.cpp).
-- Only used while an online game is hosted or joined (g_CoopNetRole 1 / 2);
-- every wrapped function passes straight through otherwise.
-- The host's level scripts decide. Entity states and who sits where come from the
-- game's own network code; here: events that only change what is seen or heard,
-- objectives, messages, sounds, videos, water.
Coop_NW_Version = 1;
g_CoopNetRole = 0;
g_NWDepth = 0;        -- > 0: a level event is running
g_NWLog = {};         -- entity id -> events that happened to it, in order (for a player who joins later)
g_NWMis = {};
g_NWSnd = {};
g_NWWater = {};
g_NWObj = "";
g_NWDone = {};

-- What the others only see or hear. Not here: what entity states carry (doors, lifts,
-- blown up things), hiding and moving (sent by the C++ part), pickups, people, vehicles.
Coop_NW_Events = {
	AnimObject = { "StartAnimation", "StopAnimtion", "HideAttached", "ShowAttached" },
	BasicEntity = { "ResetAnimation", "StartAnimation", "StopAnimtion", "SwitchToMaterialOriginal", "SwitchToMaterial1", "SwitchToMaterial2", "Remove" },
	AIObject = { "Hide", "Show" },
	PlaceableGeneric = { "Hide", "Show" },
	SaveableBasicEntity = { "ResetAnimation", "StartAnimation", "StopAnimtion", "SwitchToMaterialOriginal", "SwitchToMaterial1", "SwitchToMaterial2" },
	DestroyableObject = { "UnHide", "SwitchToMaterialOriginal", "SwitchToMaterial1", "SwitchToMaterial2" },
	ShootTarget = { "StartAnimation", "StopAnimtion" },
	SwingingObject = { "AddImpulse", "Activate" },
	ChainSwing = { "ChainBroken" },
	Rope = { "DoDrop" },
	DynamicLight = { "Enable", "Disable", "Shake", "SwitchToMaterialOriginal", "SwitchToMaterial1", "SwitchToMaterial2" },
	EnvColor = { "Enable", "Disable" },
	Fog = { "Enable", "Disable" },
	ViewDist = { "Enable", "Disable" },
	MissionHint = { "Play", "Stop", "Enable", "Disable" },
	MusicMoodSelector = { "SetMood", "SetDefaultMood", "ResetDefaultMood" },
	MusicThemeSelector = { "SetTheme", "Reset" },
	SoundSpot = { "Play", "Stop", "Enable", "Disable" },
	ParticleEffect = { "Pulse" },
	ParticleSpray = { "Enable", "Disable" },
	Ladder = { "Unhide" },
	AutomaticElevator = { "ResetAnimation", "StartAnimation" },
};
-- Over in a moment: not repeated for somebody who joins later.
Coop_NW_Once = { Pulse = 1, AddImpulse = 1, Shake = 1 };

-- These act on their own where they are: on the host only.
Coop_NW_HostOnly = { "ProximityTrigger", "ProximityKeyTrigger", "AreaTrigger", "DelayTrigger", "MultipleTrigger", "AITrigger",
	"ImpulseTrigger", "SmartProximityTrigger", "VisibilityTrigger", "BoatTrampolineTrigger", "DamageArea", "ProximityDamage", "GameEvent" };

function Coop_NW_Say(name, text)
	Game:CoopNetSend(0, name, text);
end

---------------------------------------------------------------------------
-- Wrapping.
---------------------------------------------------------------------------
-- How many functions of ours lie around one of the game's: one or two is right. A number
-- that grows from level to level means that something is wrapped again and again.
if (not g_CoopDepth) then g_CoopDepth = {}; end
function Coop_Wrapped(f, w)
	local n = (g_CoopDepth[f] or 0) + 1;
	g_CoopDepth[w] = n;
	return w;
end

function Coop_WrapReport(text)
	local most, n = 0, 0;
	for f, d in g_CoopDepth do n = n + 1; if (d > most) then most = d; end end
	Game:CoopTrack("scripts: "..text.."; "..n.." functions wrapped, at most "..most.." around one");
end

function Coop_NW_Mute(f)
	return Coop_Wrapped(f, function(a, b, c, d)
		if (g_CoopNetRole == 2) then return; end
		return %f(a, b, c, d);
	end);
end

-- (music also changes where each player walks: that stays on every PC)
Coop_NW_Own = { MusicMoodSelector = 1, MusicThemeSelector = 1, PlaceableGeneric = 1 };

function Coop_NW_WrapEvent(f, k, own)
	return Coop_Wrapped(f, function(self, a, b)
		if (g_CoopNetRole == 2 and not g_NWReplay and not %own) then return; end
		local r = %f(self, a, b);
		if (g_CoopNetRole == 1) then Coop_NW_Note(self, %k); end
		return r;
	end);
end

function Coop_NW_WrapBoom(f)
	return Coop_Wrapped(f, function(self, a, b)
		if (g_CoopNetRole == 2) then return; end
		if (g_CoopNetRole == 1 and type(self) == "table" and self.id) then Coop_NW_Say("Boom", self.id); end
		return %f(self, a, b);
	end);
end

function Coop_NW_PatchClass(name)
	local c = getglobal(name);
	if (type(c) ~= "table" or g_NWDone[name] == c) then return; end
	g_NWDone[name] = c;
	local evs = Coop_NW_Events[name];
	if (evs) then
		for i = 1, getn(evs) do
			local k = "Event_"..evs[i];
			if (type(c[k]) == "function") then c[k] = Coop_NW_WrapEvent(c[k], evs[i], Coop_NW_Own[name]); end
		end
	end
	for i = 1, getn(Coop_NW_HostOnly) do
		if (Coop_NW_HostOnly[i] == name) then Coop_NW_PatchHostOnly(c); end
	end
	if (type(c.Explode) == "function" and type(c.Event_Explode) == "function") then
		c.Explode = Coop_NW_WrapBoom(c.Explode);
	end
	if (name == "Door" or name == "AutomaticDoor") then Coop_NW_PatchDoor(c, name); end
	if (name == "RaisingWater" and type(c.OnTimer) == "function") then
		local f = c.OnTimer;
		c.OnTimer = function(self)
			if (g_CoopNetRole == 2) then return; end
			g_NWWater[self.id] = g_NWWater[self.id] or -1000;
			return %f(self);
		end
	end
	if (name == "Paraglider") then Coop_NW_PatchGlider(c); end
	if (Coop_NW_IsGunCar(c)) then Coop_NW_PatchGunCar(c); end
	if (name == "AutomaticElevator") then Coop_NW_PatchLift(c); end
	if (name == "BreakableObject" and type(c.Dead) == "table" and type(c.Dead.OnBeginState) == "function") then
		-- (which way it was hit stays on the host)
		local f = c.Dead.OnBeginState;
		c.Dead.OnBeginState = function(self)
			if (g_CoopNetRole == 2) then
				if (not self.deathVector) then self.deathVector = {x=0,y=0,z=1}; end
				if (self.DyingSound) then Sound:PlaySound(self.DyingSound); end
			end
			return %f(self);
		end
	end
end

-- The Buggy's gun seat (Coop_GunSeat in CoopLevel.lua, which a joined PC does not have):
-- the host's script makes it, here it is made when the host puts somebody there. The
-- vehicle's weapon goes by the seat on every PC: to the gunner, away from the driver.
function Coop_NW_IsGunCar(v)
	return type(v) == "table" and v.fileGunModel == "Objects/Vehicles/Mounted_gun/mounted_gun_buggy.cga"
		and type(v.driverT) == "table" and type(v.passengersTT) == "table" and (v.gunnerT == nil or v.CoopGunSeat == 1);
end

function Coop_NW_GunSeat(v)
	if (type(Coop_GunSeat) == "function") then return Coop_GunSeat(v); end
	local src = v.passengersTT[1];
	if (v.gunnerT or type(src) ~= "table" or not v.cnt or not v.cnt.SetWeaponName) then return v.gunnerT; end
	local g = {};
	for k, f in src do g[k] = f; end
	g.type = PVS_GUNNER;
	g.in_helper = "gun";
	g.out_ang = 180;
	g.message = "@gunnerhumvee";
	g.entity = nil;
	g.exitPos = nil;
	g.state = 0;
	g.time = 0;
	g.exittime = 0;
	g.entertime = 0;
	v.gunnerT = g;
	v.CoopGunSeat = 1;
	v.cnt:SetWeaponName("VehicleMountedAutoMG", "VehicleMountedAutoMG");
	Game:CoopTrack("online: "..tostring(v:GetName()).." gets its gun seat here too");
	return g;
end

function Coop_NW_PatchGunCar(c)
	local tabs = { c.Client, c.Server };
	for i = 1, 2 do
		if (type(tabs[i]) == "table") then
			for k, s in tabs[i] do
				if (type(s) == "table" and not s.NWGunBind) then
					if (type(s.OnBind) == "function") then
						s.NWGunBind = 1;
						local f = s.OnBind;
						s.OnBind = function(self, player, n)
							if (n == 1 and (not self.gunnerT) and Coop_NW_IsGunCar(self)) then Coop_NW_GunSeat(self); end
							local r = %f(self, player, n);
							-- (standing at the gun, not on top of it: on the host VC.UserEntered does this)
							if (n == 1 and self.CoopGunSeat and self.gunnerT and self.gunnerT.entity and Coop_GunPlace) then Coop_GunPlace(self, self.gunnerT); end
							return r;
						end
					end
					if (type(s.OnUnBind) == "function") then
						s.NWGunBind = 1;
						local f = s.OnUnBind;
						s.OnUnBind = function(self, player, n)
							if (n == 1 and not self.gunnerT) then return; end
							return %f(self, player, n);
						end
					end
				end
			end
		end
	end
end

-- (the text at the door: "gunner" only when the host would really give that seat)
function Coop_NW_FreeSeat(self, player)
	local g = self.CoopGunSeat and self.gunnerT;
	if (g_CoopNetRole ~= 2 or not g or g.entity) then return Coop_NW_FreeSeatOrig(self, player); end
	self.gunnerT = nil;
	local t = Coop_NW_FreeSeatOrig(self, player);
	self.gunnerT = g;
	return t;
end

-- The game ends a flight in a client function (OnCollide): on a joined PC only that PC
-- put its pilot down, the host still had them in the air. There the touch is reported,
-- the host ends the flight for everybody.
function Coop_NW_PatchGlider(c)
	if (type(c.OnCollide) == "function") then
		local f = c.OnCollide;
		c.OnCollide = function(self, hit)
			if (g_CoopNetRole == 1 and self.NWDrivenAt and _time >= self.NWDrivenAt and _time - self.NWDrivenAt < 0.5) then
				-- (a joined pilot: here it only follows their path, their own PC says when it lands)
				return VC.OnCollideClient(self, hit);
			end
			if (g_CoopNetRole ~= 2) then return %f(self, hit); end
			VC.OnCollideClient(self, hit);
			if (type(hit) ~= "table" or not hit.fSpeed or hit.fSpeed <= .1) then return; end
			if (type(self.driverT) ~= "table" or not self.driverT.entity) then return; end
			if (self.NWLandAt and _time >= self.NWLandAt and _time - self.NWLandAt < 0.5) then return; end
			self.NWLandAt = _time;
			Coop_NW_Say("Land", self.id);
		end
	end
	if (type(c.OnContactServer) == "function") then
		-- (when they took off: news from before that do not count)
		local g = c.OnContactServer;
		c.OnContactServer = function(self, player)
			local was = self.driverT and self.driverT.entity;
			local r = %g(self, player);
			if (self.driverT and self.driverT.entity and self.driverT.entity ~= was) then self.NWStartAt = _time; end
			return r;
		end
	end
end

-- Client: the host took somebody out of a seat, and the game's own script did not let
-- them go here (a glider has nothing for that: it is in no multiplayer level).
function Coop_NW_LeftOut(vid, pid)
	local v = System:GetEntity(vid);
	local p = System:GetEntity(pid);
	if (type(v) ~= "table" or type(p) ~= "table" or type(VC) ~= "table") then return; end
	local t = v.driverT;
	if (type(v.passengerLimit) == "number") then t = VC.FindUserTable(v, p) or t; end
	if (type(t) ~= "table") then return; end
	local was = t.entity;
	t.entity = p;
	VC.ReleaseUser(v, t);
	if (was and was ~= p) then t.entity = was; end
end

-- Client: somebody sits in this vehicle on the host's PC: the pose of that seat, and for a
-- helicopter (no seats here at all) the seat itself.
function Coop_NW_Sit(vid, pid, n)
	local v = System:GetEntity(vid);
	local p = System:GetEntity(pid);
	if (type(v) ~= "table" or type(p) ~= "table" or not p.cnt) then return; end
	local anim;
	if (v.hely) then
		if (n == 1) then anim = "heli_gunner"; else anim = "sidle"; end
		p.theVehicle = v;
		p.NWHeli = 1;
		p:ActivatePhysics(0);
	elseif (type(VC) == "table" and type(v.passengerLimit) == "number" and type(v.passengersTT) == "table") then
		local t = VC.FindUserTable(v, p);
		if (t) then anim = t.sit_anim; end
	end
	if (anim) then p:StartAnimation(0, anim, 0, 0, 1); end
end

function Coop_NW_HeliOut(pid)
	local p = System:GetEntity(pid);
	if (type(p) ~= "table" or not p.NWHeli) then return; end
	p.NWHeli = nil;
	p.theVehicle = nil;
	p:ActivatePhysics(1);
	p:ResetAnimation(0);
end

-- Client: this vehicle is driven from here. A chain that ties it to something (Boat:
-- boatpull and its raft) lets go of it here, for the driver's PC keeps loose things where
-- the host has them, and the raft held the boat. On the host it is tied as before.
function Coop_NW_FreeChains(vid)
	local v = System:GetEntity(vid);
	local list = System:GetEntities();
	if (type(v) ~= "table" or type(list) ~= "table") then return; end
	local name = v:GetName();
	for i, c in list do
		local pr = type(c) == "table" and c.Properties;
		if (type(pr) == "table" and type(c.Event_ChainBroken) == "function" and pr.rope_name and c.bWasDetached ~= 1 and (pr.AttachTo == name or pr.AttachToUp == name)) then
			local rp = { entity_id_1 = -1, entity_id_2 = -2, bCheckCollisions = 0 };
			local other = pr.AttachTo;
			if (other == name) then other = pr.AttachToUp; end
			-- (a boat that hangs from the scenery, as in Carrier, stays up until somebody cuts it)
			local e;
			if (other and other ~= "") then e = System:GetEntityByName(other); end
			local ropes = 0;
			if (e) then
				rp.entity_id_1 = e.id;
				c.bWasReset = 0;
				c.bWasDetached = 1;
				c.NWFreed = 1;
				ropes = pr.num_ropes or 1;
			end
			for k = 1, ropes do
				local rope = pr.rope_name;
				if (k > 1 or (pr.num_ropes or 1) > 1) then rope = rope..k; end
				c:SetCharacterPhysicParams(0, rope, PHYSICPARAM_ROPE, rp);
			end
			if (e and Game.CoopTrack) then Game:CoopTrack("online: chain "..tostring(c:GetName()).." lets go of "..tostring(name).." on this PC"); end
		end
	end
end

function Coop_Net_Land(from, text)
	if (g_CoopNetRole ~= 1) then return; end
	local v = System:GetEntity(tonumber(text));
	if (type(v) ~= "table" or not v.bParaglider or type(v.driverT) ~= "table") then return; end
	local s = Coop_Slot(v.driverT.entity);
	if (not s or s < 2) then return; end
	if (v.NWStartAt and _time >= v.NWStartAt and _time - v.NWStartAt < 1.5) then return; end
	if (Game.CoopTrack) then Game:CoopTrack("online: P"..s.." has landed with "..tostring(v:GetName()).." (their PC says so)"); end
	VC.EveryoneOutForce(v);
end

function Coop_NW_PatchHostOnly(c)
	local todo = {};
	for k, f in c do
		if (type(k) == "string" and type(f) == "function" and strsub(k, 1, 6) == "Event_") then todo[k] = f; end
	end
	for k, f in todo do c[k] = Coop_NW_Mute(f); end
	local done = {};
	Coop_NW_MuteStates(c, done);
	if (type(c.Client) == "table") then Coop_NW_MuteStates(c.Client, done); end
end

function Coop_NW_MuteStates(c, done)
	for s, t in c do
		if (type(t) == "table" and not done[t]) then
			done[t] = 1;
			local todo = {};
			for k, f in t do
				if (type(k) == "string" and type(f) == "function" and strsub(k, 1, 2) == "On" and k ~= "OnInit" and k ~= "OnShutDown") then todo[k] = f; end
			end
			for k, f in todo do t[k] = Coop_NW_Mute(f); end
		end
	end
end

-- A lift that has arrived: the game takes its speed away on the server only. On a joined PC
-- it went on rising through the floor of the top stop, was put back every few seconds and
-- carried the player off (Research, 381). It stops there now, exactly at its stop.
function Coop_NW_PatchLift(c)
	if (type(c.Client) ~= "table") then return; end
	for state, dir in { Opening = 1, Closing = -1 } do
		local t = c.Client[state];
		if (type(t) == "table" and type(t.OnBeginState) == "function") then
			local f = t.OnBeginState;
			t.OnBeginState = function(self)
				self.nwDir = %dir;
				-- (joined, or a checkpoint loaded, with the lift up: this PC counts from the start
				-- stop and would drop it there at once; it sets off from where it is)
				if (g_CoopNetRole == 2 and self.base_pos) then
					local b, q, p = self.base_pos, self.Properties.Direction, self:GetPos();
					local n = q.X * q.X + q.Y * q.Y + q.Z * q.Z;
					if (n > 0) then
						local d = ((p.x - b.x) * q.X + (p.y - b.y) * q.Y + (p.z - b.z) * q.Z) * (self.MoveDir or 1) / n;
						if (d < 0) then d = 0; elseif (d > self.Properties.MovingDistance) then d = self.Properties.MovingDistance; end
						self.Distance = d;
					end
				end
				return %f(self);
			end
		end
	end
	local t = c.Client.Idle;
	if (type(t) ~= "table" or type(t.OnBeginState) ~= "function") then return; end
	local f = t.OnBeginState;
	t.OnBeginState = function(self)
		local r = %f(self);
		local dir = self.nwDir;
		self.nwDir = nil;
		if (g_CoopNetRole == 2 and dir and self.base_pos and not self.DuringLoading) then
			local p, b = self.Properties, self.base_pos;
			if (dir > 0) then self.Distance = p.MovingDistance; self.InUpPos = 1; else self.Distance = 0; self.InUpPos = nil; end
			local d = self.Distance * (self.MoveDir or 1);
			self:SetPos({ x = b.x + p.Direction.X * d, y = b.y + p.Direction.Y * d, z = b.z + p.Direction.Z * d });
			self:SetPhysicParams(PHYSICPARAM_VELOCITY, { v = { x = 0, y = 0, z = 0 } });
		end
		return r;
	end
end

function Coop_NW_PatchDoor(c, name)
	-- a door here never opens by itself because something stands in it: the host decides
	if (type(c.IsCollisionFree) == "function") then
		local f = c.IsCollisionFree;
		c.IsCollisionFree = function(self)
			if (g_CoopNetRole == 2) then return 1; end
			return %f(self);
		end
	end
	if (name ~= "Door") then return; end
	if (type(c.Event_Open) == "function") then
		local f = c.Event_Open;
		c.Event_Open = function(self, sender)
			if (g_CoopNetRole == 2 and not self.WhoOpens) then self.WhoOpens = Coop_NW_Nearest(self); end
			return %f(self, sender);
		end
	end
	if (type(c.Event_Opened) == "function") then
		local f = c.Event_Opened;
		c.Event_Opened = function(self, sender)
			-- joined while it stands open: it was never seen opening
			if (g_CoopNetRole == 2 and self.lastEvent ~= 1 and self.lastEvent ~= 3) then
				self:OpenDoor(1);
				if (self.Properties.bUsePortal == 1) then System:ActivatePortal(self:GetPos(), 1, self.id); end
			end
			return %f(self, sender);
		end
	end
end

function Coop_NW_Nearest(e)
	local q = e:GetPos();
	local x = q.x; local y = q.y; local z = q.z;
	local best = nil; local bd = 100;
	for i, p in System:GetEntities() do
		if (type(p) == "table" and p.type == "Player" and p.GetPos) then
			local m = p:GetPos();
			local d = (m.x - x) * (m.x - x) + (m.y - y) * (m.y - y) + (m.z - z) * (m.z - z);
			if (d < bd) then bd = d; best = p; end
		end
	end
	return best;
end

-- While everybody waits (lobby, somebody loads) the level stands still: what it wants to
-- do, such as the trigger player 1 starts in, comes when the game goes on and all see it.
g_NWHeld = {};
function Coop_NW_Hold(on)
	if (on == 1) then g_NWHold = 1; Coop_NW_PatchClocks(); return; end
	g_NWHold = nil;
	local l = g_NWHeld;
	g_NWHeld = {};
	if (on ~= 0) then return; end
	if (getn(l) > 0) then Game:CoopTrack("online: "..getn(l).." level event(s) held during the wait happen now"); end
	for i = 1, getn(l) do
		local s = l[i][1];
		if (type(s) == "table" and s.id and System:GetEntity(s.id) == s) then BroadcastEvent(s, l[i][2]); end
	end
end

-- Level events: the host's only; what they say and play goes to the others too.
function Coop_NW_Broadcast(sender, ev)
	if (g_CoopNetRole == 2) then return; end
	if (g_CoopNetRole ~= 1) then return Coop_NW_BroadcastOrig(sender, ev); end
	if (g_NWHold) then
		tinsert(g_NWHeld, { sender, ev });
		return;
	end
	g_NWDepth = g_NWDepth + 1;
	local r = Coop_NW_BroadcastOrig(sender, ev);
	g_NWDepth = g_NWDepth - 1;
	return r;
end

function Coop_NW_WrapMission(f)
	return Coop_Wrapped(f, function(a, b, c, d)
		if (g_CoopNetRole ~= 1) then return %f(a, b, c, d); end
		g_NWDepth = g_NWDepth + 1;
		local r = %f(a, b, c, d);
		g_NWDepth = g_NWDepth - 1;
		return r;
	end);
end

function Coop_NW_AddMessage(h, text, life, beep, kill)
	if (g_CoopNetRole == 1 and g_NWDepth > 0 and type(text) == "string") then Coop_NW_Say("Msg", text); end
	return Coop_NW_AddMessageOrig(h, text, life, beep, kill);
end

function Coop_NW_LoadSound(s, name, a, b, c, d, e)
	local h = nil;
	if (a == nil) then h = Coop_NW_LoadSoundOrig(s, name); else h = Coop_NW_LoadSoundOrig(s, name, a, b, c, d, e); end
	if (g_CoopNetRole == 1 and g_NWDepth > 0 and h and type(name) == "string") then g_NWSnd[h] = name; end
	return h;
end

function Coop_NW_PlaySound(s, h, v)
	if (g_CoopNetRole == 1 and g_NWDepth > 0 and h and g_NWSnd[h]) then Coop_NW_Say("Sound", g_NWSnd[h]); end
	if (v == nil) then return Coop_NW_PlaySoundOrig(s, h); end
	return Coop_NW_PlaySoundOrig(s, h, v);
end

function Coop_NW_Video(ui, name, msg, page, back, skip)
	if (g_CoopNetRole == 1 and type(name) == "string" and not page) then
		g_NWHostVideo = name;
		local s = "0";
		if (skip and tonumber(skip) ~= 0) then s = "1"; end
		Coop_NW_Say("Video", name.."|"..s);
	end
	return Coop_NW_VideoOrig(ui, name, msg, page, back, skip);
end

-- A story video is over, by itself or skipped. The host's takes everybody's with it;
-- a skip on a joined PC asks the host for that. A PC that cannot play a video has
-- none and is waited for by nobody.
function Coop_NW_VideoOver()
	if (g_CoopNetRole == 1 and g_NWHostVideo) then
		local name = g_NWHostVideo;
		g_NWHostVideo = nil;
		Coop_NW_Say("VidEnd", name);
	elseif (g_CoopNetRole == 2) then g_NWVideo = nil; end
end

function Coop_NW_StopVideo(ui)
	-- A skip is a vote (CoopVote.cpp): it only goes through when everybody agreed
	-- (g_CoopForceStop = 1, set by whoever ends the video for everybody).
	if (g_CoopForceStop ~= 1 and Game.CoopVoteVideo and type(UI.PageCutScenePlayer) == "table" and type(UI.PageCutScenePlayer.GUI) == "table") then
		local playing = UI.PageCutScenePlayer.GUI.CutScene:IsPlaying();
		if (playing and tonumber(playing) ~= 0 and Game:CoopVoteVideo() == 1) then return; end
	end
	if (g_CoopNetRole == 2 and g_NWVideo) then
		local on = UI.PageCutScenePlayer.GUI.CutScene:IsPlaying();
		if (on and tonumber(on) ~= 0) then
			Game:CoopTrack("online: story video "..g_NWVideo.." skipped here, the host is asked");
			Coop_NW_Say("VidSkip", g_NWVideo);
		end
	end
	Coop_NW_VideoOver();
	return Coop_NW_StopVideoOrig(ui);
end

function Coop_NW_VideoFinished(page)
	Coop_NW_VideoOver();
	return Coop_NW_VideoFinishedOrig(page);
end

-- (also without online: a skipped video is a vote in every co-op game)
function Coop_NW_PatchStop()
	if (UI and type(UI.StopCutScene) == "function" and UI.StopCutScene ~= Coop_NW_StopVideo and type(UI.PageCutScenePlayer) == "table") then
		Coop_NW_StopVideoOrig = UI.StopCutScene;
		UI.StopCutScene = Coop_NW_StopVideo;
	end
end

-- Again and again: scripts that load anew bring back the game's own functions.
function Coop_NW_Patch()
	if (g_CoopNetRole == 0) then return; end
	if (type(BroadcastEvent) == "function") then
		if (Coop_Broadcast and BroadcastEvent == Coop_Broadcast) then
			if (Coop_BroadcastOrig ~= Coop_NW_Broadcast) then
				Coop_NW_BroadcastOrig = Coop_BroadcastOrig;
				Coop_BroadcastOrig = Coop_NW_Broadcast;
			end
		elseif (BroadcastEvent ~= Coop_NW_Broadcast) then
			Coop_NW_BroadcastOrig = BroadcastEvent;
			BroadcastEvent = Coop_NW_Broadcast;
		end
	end
	if (type(Hud) == "table" and type(Hud.AddMessage) == "function" and Hud.AddMessage ~= Coop_NW_AddMessage) then
		Coop_NW_AddMessageOrig = Hud.AddMessage;
		Hud.AddMessage = Coop_NW_AddMessage;
	end
	if (Sound and type(Sound.LoadSound) == "function" and Sound.LoadSound ~= Coop_NW_LoadSound) then
		Coop_NW_LoadSoundOrig = Sound.LoadSound;
		Sound.LoadSound = Coop_NW_LoadSound;
	end
	if (Sound and type(Sound.PlaySound) == "function" and Sound.PlaySound ~= Coop_NW_PlaySound) then
		Coop_NW_PlaySoundOrig = Sound.PlaySound;
		Sound.PlaySound = Coop_NW_PlaySound;
	end
	-- (CoopLevel.lua puts its own function around the game's once: ours goes under it)
	if (UI and Coop_PlayCutSceneOrig and Coop_PlayCutSceneOrig ~= Coop_NW_Video) then
		Coop_NW_VideoOrig = Coop_PlayCutSceneOrig;
		Coop_PlayCutSceneOrig = Coop_NW_Video;
	end
	Coop_NW_PatchStop();
	if (UI and type(UI.PageCutScenePlayer) == "table" and type(UI.PageCutScenePlayer.Finished) == "function" and UI.PageCutScenePlayer.Finished ~= Coop_NW_VideoFinished) then
		Coop_NW_VideoFinishedOrig = UI.PageCutScenePlayer.Finished;
		UI.PageCutScenePlayer.Finished = Coop_NW_VideoFinished;
	end
	if (g_CoopNetRole == 1 and type(Mission) == "table") then
		local todo = {};
		for k, f in Mission do
			if (type(k) == "string" and type(f) == "function" and not g_NWMis[f]) then
				-- (events: after CoopLevel.lua's own wrapper is on them)
				if (strsub(k, 1, 6) ~= "Event_" or (g_CoopMissionWrapped and g_CoopMissionWrapped[f])) then todo[k] = f; end
			end
		end
		for k, f in todo do
			local w = Coop_NW_WrapMission(f);
			g_NWMis[w] = 1;
			if (g_CoopMissionWrapped) then g_CoopMissionWrapped[w] = 1; end
			Mission[k] = w;
		end
	end
end

function Coop_NW_Start(role)
	g_CoopNetRole = role;
	g_NWDepth = 0;
	if (role == 0) then return; end
	for name, evs in Coop_NW_Events do Coop_NW_PatchClass(name); end
	for i = 1, getn(Coop_NW_HostOnly) do Coop_NW_PatchClass(Coop_NW_HostOnly[i]); end
	local more = { "Door", "AutomaticDoor", "RaisingWater", "BreakableObject", "PlaceableExplo", "PlaceableGeneric", "Radio", "ProximityMine", "AreaMine", "FrogMine", "Paraglider" };
	for i = 1, getn(more) do Coop_NW_PatchClass(more[i]); end
	Coop_NW_Patch();
end

-- Another level or a checkpoint: everything there starts anew.
function Coop_NW_Reset()
	g_NWLog = {};
	g_NWSnd = {};
	g_NWWater = {};
	g_NWObj = "";
	g_NWDepth = 0;
	g_NWHeld = {};
end

---------------------------------------------------------------------------
-- Host.
---------------------------------------------------------------------------
function Coop_NW_Note(e, k)
	if (type(e) ~= "table" or not e.id) then return; end
	Coop_NW_Say("Event", e.id.." "..k);
	if (Coop_NW_Once[k]) then return; end
	if ((k == "Play") and (type(e.Properties) ~= "table" or e.Properties.bLoop ~= 1)) then return; end
	local old = g_NWLog[e.id];
	local l = {};
	if (old) then
		for i = 1, getn(old) do
			if (old[i] ~= k) then l[getn(l) + 1] = old[i]; end
		end
	end
	l[getn(l) + 1] = k;
	g_NWLog[e.id] = l;
end

function Coop_NW_Num(v)
	return format("%.2f", tonumber(v) or 0);
end

function Coop_NW_Objectives()
	if (type(Hud) ~= "table") then return ""; end
	local s = "";
	if (type(Hud.objectives) == "table") then
		for i = 1, getn(Hud.objectives) do
			local o = Hud.objectives[i];
			if (type(o) == "table" and type(o.text) == "string") then
				local p = o.pos;
				if (type(p) ~= "table") then p = {x=0,y=0,z=0}; end
				local done = 0; if (o.completed) then done = 1; end
				s = s.."O|"..Coop_NW_Num(p.x).."|"..Coop_NW_Num(p.y).."|"..Coop_NW_Num(p.z).."|"..done.."|"..gsub(o.text, "\n", " ").."\n";
			end
		end
	end
	local r = Hud.radarObjective;
	if (type(r) == "table") then s = s.."R|"..Coop_NW_Num(r.x).."|"..Coop_NW_Num(r.y).."|"..Coop_NW_Num(r.z).."|0|-\n"; end
	return s;
end

function Coop_NW_Show()
	local s = "";
	if (type(Hud) == "table" and type(Hud.DisplayControl) == "table") then
		for k, v in Hud.DisplayControl do
			if (type(k) == "string" and strsub(k, 1, 5) == "bShow" and type(v) == "number") then s = s.."S|"..v.."|0|0|0|"..k.."\n"; end
		end
	end
	return s;
end

-- Four times a second.
function Coop_NW_Tick(force)
	g_NWDepth = 0;
	Coop_NW_Patch();
	if (g_CoopNetRole ~= 0) then Coop_NW_PatchClocks(); end
	if (g_CoopNetRole == 2) then Coop_NW_PatchSeats(); end
	if (g_CoopNetRole ~= 1) then return; end
	local s = Coop_NW_Objectives()..Coop_NW_Show();
	if (s ~= g_NWObj or force) then
		g_NWObj = s;
		Coop_NW_Say("Goals", s);
	end
	for id, was in g_NWWater do
		local e = System:GetEntity(id);
		if (type(e) == "table" and e.currlevel and (e.currlevel ~= was or force)) then
			g_NWWater[id] = e.currlevel;
			Coop_NW_Say("Water", id.." "..format("%.4f", e.currlevel));
		end
	end
end

-- A player's PC has the level: what happened here so far. 
function Coop_NW_Joined(player)
	g_NWObj = "";
	local s = Coop_NW_Objectives()..Coop_NW_Show();
	Game:CoopNetSend(player, "Goals", s);
	for id, l in g_NWLog do
		if (System:GetEntity(id)) then
			for i = 1, getn(l) do Game:CoopNetSend(player, "Event", id.." "..l[i]); end
		end
	end
	for id, was in g_NWWater do
		local e = System:GetEntity(id);
		if (type(e) == "table" and e.currlevel) then Game:CoopNetSend(player, "Water", id.." "..format("%.4f", e.currlevel)); end
	end
end

-- Called for each level entity when somebody joins.
function Coop_NW_JoinEntity(id, player)
	local e = System:GetEntity(id);
	if (type(e) ~= "table") then return; end
	if (e.animstarted == 1 and not g_NWLog[id]) then Game:CoopNetSend(player, "Event", id.." StartAnimation"); end
	if (type(e.Distance) == "number" and type(e.base_pos) == "table") then
		Game:CoopNetSend(player, "Lift", id.." "..format("%.3f", e.Distance).." "..(e.InUpPos or 0).." "..(e.bActive or 1));
	end
	-- (a sound that a checkpoint started or switched off again)
	if (type(e.PlaySound) == "function" and e.bEnabled ~= nil and not g_NWLog[id]) then
		if (e.bEnabled == 0) then Game:CoopNetSend(player, "Event", id.." Disable"); end
		if (e.started == 1 and type(e.Properties) == "table" and e.Properties.bLoop == 1) then Game:CoopNetSend(player, "Event", id.." Play"); end
	end
	if (e.bWasDetached == 1 and not e.NWFreed and not g_NWLog[id]) then Game:CoopNetSend(player, "Event", id.." ChainBroken"); end
end

---------------------------------------------------------------------------
-- The others: called by the host's messages (from = 1, the host).
---------------------------------------------------------------------------
function Coop_NW_Words(text)
	local w = {};
	gsub(text, "([^ ]+)", function(a) tinsert(%w, a); end);
	return w;
end

function Coop_Net_Event(from, text)
	if (g_CoopNetRole ~= 2) then return; end
	local w = Coop_NW_Words(text);
	local e = System:GetEntity(tonumber(w[1]) or 0);
	if (type(e) ~= "table" or not w[2]) then return; end
	if (w[2] == "ChainBroken") then Coop_NW_BreakChain(e); end
	local f = e["Event_"..w[2]];
	if (type(f) ~= "function") then return; end
	g_NWReplay = 1;
	call(f, {e, e}, "x", nil);
	g_NWReplay = nil;
end

-- (as ChainSwing:OnDamage does)
function Coop_NW_BreakChain(e)
	if (e.bWasDetached == 1 or type(e.Properties) ~= "table") then return; end
	local rp = { entity_id_1 = -1, entity_id_2 = -2 };
	local up = e.Properties.AttachToUp;
	if (up and up ~= "") then
		local ent = System:GetEntityByName(up);
		if (ent) then
			rp.entity_id_1 = ent.id;
			if (e.Properties.AttachToPartUp) then rp.entity_part_id_1 = e.Properties.AttachToPartUp; end
		end
	end
	e:SetCharacterPhysicParams(0, e.Properties.rope_name, PHYSICPARAM_ROPE, rp);
	e.bWasDetached = 1;
end

function Coop_Net_Boom(from, text)
	if (g_CoopNetRole ~= 2) then return; end
	local e = System:GetEntity(tonumber(text) or 0);
	if (type(e) ~= "table") then return; end
	local fx = nil; local size = 1;
	local d = e.Properties;
	if (type(e.explosion_effect) == "string") then fx = e.explosion_effect; if (type(d) == "table") then size = d.ExplosionScale or 1; end
	elseif (type(d) == "table") then
		if (type(d.ExplosionTable) == "string" and d.bExplosion == 1) then fx = d.ExplosionTable;
		elseif (type(d.ExplosionEffect) == "string") then fx = d.ExplosionEffect; size = d.ExplosionScale or 1; end
	end
	local q = e:GetPos();
	local pos = {x=q.x, y=q.y, z=q.z};
	if (fx and fx ~= "") then Particle:SpawnEffect(pos, {x=0,y=0,z=1}, fx, size);
	elseif (e.ExplosionParams and Materials and Materials.mat_default) then
		ExecuteMaterial(pos, {x=0,y=0,z=-0.1}, Materials.mat_default.projectile_hit, 1);
	else return; end
	if (CreateEntityLight) then CreateEntityLight(e, 7, 1, 1, 0.7, 0.5, pos); end
end

function Coop_Net_Msg(from, text)
	if (g_CoopNetRole == 2 and type(Hud) == "table" and Hud.AddMessage) then Hud:AddMessage(text); end
end

function Coop_Net_Sound(from, text)
	if (g_CoopNetRole ~= 2) then return; end
	g_NWLastSound = Sound:LoadSound(text);
	if (g_NWLastSound) then Sound:PlaySound(g_NWLastSound); end
end

function Coop_Net_Video(from, text)
	if (g_CoopNetRole ~= 2 or not UI or type(UI.PlayCutSceneEx) ~= "function") then return; end
	local at = strfind(text, "|", 1, 1);
	if (not at) then return; end
	local name = strsub(text, 1, at - 1);
	if (Coop_VideoFile and not Coop_VideoFile(name)) then
		Game:CoopTrack("online: the host shows the video "..name..", it cannot be played here");
		return;
	end
	Game:CoopTrack("online: the host shows the video "..name);
	g_NWVideo = name;
	UI:PlayCutSceneEx(name, nil, nil, nil, tonumber(strsub(text, at + 1)) or 1);
end

-- (to the host: somebody on a joined PC skipped it)
function Coop_Net_VidSkip(from, name)
	if (g_CoopNetRole ~= 1 or g_NWHostVideo ~= name or not UI) then return; end
	local can = UI.PageCutScenePlayer.bCanSkip;
	if (not can or tonumber(can) == 0) then return; end
	Game:CoopTrack("online: P"..from.." votes to skip the story video "..name);
	if (Game.CoopVoteFrom) then Game:CoopVoteFrom(from); end
end

function Coop_Net_VidEnd(from, name)
	if (g_CoopNetRole ~= 2 or g_NWVideo ~= name or not UI) then return; end
	Game:CoopTrack("online: the host's video "..name.." is over");
	g_NWVideo = nil;      -- (not a skip of ours)
	g_CoopForceStop = 1;
	UI:StopCutScene();
	g_CoopForceStop = nil;
end

-- A level event shakes the camera of the whole team (Coop_MissionEvent).
function Coop_Net_Shake(from, text)
	if (g_CoopNetRole ~= 2 or type(_localplayer) ~= "table" or not _localplayer.cnt or not _localplayer.cnt.ShakeCameraL) then return; end
	_localplayer.cnt:ShakeCameraL(0.1, 8, 2);
end

-- The connection ended while a story video plays: away with it.
-- Client, vehicles: when somebody else takes the wheel or a gun, the game's script
-- switched MY keys to the vehicle's too (it asks for multiplayer, which the scripts
-- are not told).
function Coop_NW_NoMap() end

function Coop_NW_GunId(g)
	if (type(g) == "table" and not g.weaponid and g.weapon and type(WeaponClassesEx) == "table") then
		local w = WeaponClassesEx[g.weapon];
		if (type(w) == "table") then g.weaponid = w.id; end
	end
end

function Coop_NW_AddUser(self, tbl)
	Coop_NW_GunId(self.mountedWeapon);
	if (g_CoopNetRole ~= 2 or type(tbl) ~= "table" or tbl.entity == _localplayer) then return Coop_NW_AddUserOrig(self, tbl); end
	local sam = Input.SetActionMap;
	Input.SetActionMap = Coop_NW_NoMap;
	local r = call(Coop_NW_AddUserOrig, { self, tbl; n = 2 }, "x");
	Input.SetActionMap = sam;
	return r;
end

-- (another player of a joined PC at the wheel or a gun, g_CoopCouch: the keyboard stays with the first one)
function Coop_NW_SetMap(a, b)
	if (g_CoopCouch == 1) then return; end
	return Coop_NW_SetMapOrig(a, b);
end

-- A vehicle held still during a wait must not count that time: on its side for 3 s it
-- throws everybody out, for 5 s (or 15 s in water) it blows up (run 351, leaveride).
function Coop_NW_FlipOver(self, dt)
	if (not g_NWHold) then return Coop_NW_FlipOverOrig(self, dt); end
	self.flipTime = 0;
	if (self.fAbandonedTime) then self.fAbandonedTime = self.fAbandonedTime + dt; end
end

function Coop_NW_FallDamage(self, dt)
	if (not g_NWHold) then return Coop_NW_FallDamageOrig(self, dt); end
end

function Coop_NW_UnderWater(self, dt)
	if (dt and g_NWHold) then dt = 0; end
	return Coop_NW_UnderWaterOrig(self, dt);
end

function Coop_NW_PatchClocks()
	if (type(VC) ~= "table") then return; end
	if (type(VC.UpdateFlipOver) == "function" and VC.UpdateFlipOver ~= Coop_NW_FlipOver) then
		Coop_NW_FlipOverOrig = VC.UpdateFlipOver;
		VC.UpdateFlipOver = Coop_NW_FlipOver;
	end
	if (type(VC.UpdateFallDamage) == "function" and VC.UpdateFallDamage ~= Coop_NW_FallDamage) then
		Coop_NW_FallDamageOrig = VC.UpdateFallDamage;
		VC.UpdateFallDamage = Coop_NW_FallDamage;
	end
	if (type(VC.IsUnderWater) == "function" and VC.IsUnderWater ~= Coop_NW_UnderWater) then
		Coop_NW_UnderWaterOrig = VC.IsUnderWater;
		VC.IsUnderWater = Coop_NW_UnderWater;
	end
end

function Coop_NW_Entered(self, tbl)
	local r = Coop_NW_EnteredOrig(self, tbl);
	if (Coop_GunPlace and not VC.CoopPatched) then Coop_GunPlace(self, tbl); end
	return r;
end

-- VC lives on from game to game. Each wrapper goes on it once (the mark on VC itself): after an
-- own splitscreen game CoopLevel.lua's wrapper was around ours, ours went around that one too,
-- and the two called each other without end, nobody got a seat (416, joinquit).
function Coop_NW_PatchSeats()
	if (Input and Input.SetActionMap ~= Coop_NW_SetMap and Input.SetActionMap ~= Coop_NW_NoMap) then
		Coop_NW_SetMapOrig = Input.SetActionMap;
		Input.SetActionMap = Coop_NW_SetMap;
	end
	if (type(VC) == "table" and type(VC.GetAvailablePosition) == "function" and g_CoopNetRole == 2 and not VC.NWFreeSeat) then
		VC.NWFreeSeat = 1;
		Coop_NW_FreeSeatOrig = VC.GetAvailablePosition;
		VC.GetAvailablePosition = Coop_NW_FreeSeat;
	end
	if (type(VC) == "table" and type(VC.UserEntered) == "function" and g_CoopNetRole == 2 and not VC.NWEntered and not VC.CoopPatched) then
		VC.NWEntered = 1;
		Coop_NW_EnteredOrig = VC.UserEntered;
		VC.UserEntered = Coop_NW_Entered;
	end
	if (type(VC) == "table" and type(VC.AddUserT) == "function" and not VC.NWAddUser) then
		VC.NWAddUser = 1;
		Coop_NW_AddUserOrig = VC.AddUserT;
		VC.AddUserT = Coop_NW_AddUser;
	end
end

-- Client: I stand at this mounted gun (0 = at none), as the host says.
function Coop_NW_Gun(pid, gid)
	local p = System:GetEntity(pid);
	if (type(p) ~= "table" or not p.cnt) then return; end
	local was = p.current_mounted_weapon;
	if (type(was) == "table") then
		if (was.id == gid) then return; end
		if (type(was.AbortUse) == "function") then was:AbortUse(); end
		p.current_mounted_weapon = nil;
	end
	if (gid == 0) then return; end
	local g = System:GetEntity(gid);
	if (type(g) ~= "table" or type(g.OnBind) ~= "function" or not p.cnt.health or p.cnt.health <= 0) then return; end
	Coop_NW_GunId(g);
	if (not g.weaponid) then return; end
	if (g.weapon and Coop_NP_KnowWeapon) then Coop_NP_KnowWeapon(g.weapon); end
	g.isBound = nil;
	g:OnBind(p);
end

function Coop_NW_Gone()
	local on = g_NWVideo;
	g_NWVideo = nil;
	if (on and UI and UI.StopCutScene) then g_CoopForceStop = 1; UI:StopCutScene(); g_CoopForceStop = nil; end
end

function Coop_Net_Goals(from, text)
	if (g_CoopNetRole ~= 2 or type(Hud) ~= "table") then return; end
	local list = {};
	local radar = {};
	gsub(text, "([^|\n]*)|([^|]*)|([^|]*)|([^|]*)|([^|]*)|([^\n]*)\n", function(t, x, y, z, done, s)
		if (t == "O") then
			local o = { pos = {x=tonumber(x), y=tonumber(y), z=tonumber(z)}, text = s };
			if (done == "1") then o.completed = 1; end
			tinsert(%list, o);
		elseif (t == "R") then
			%radar.pos = {x=tonumber(x), y=tonumber(y), z=tonumber(z)};
		elseif (t == "S" and type(Hud.DisplayControl) == "table") then
			Hud.DisplayControl[s] = tonumber(x);
		end
	end);
	Hud.objectives = list;
	local p = radar.pos;
	local was = Hud.radarObjective;
	Hud.radarObjective = p;
	if (p and (type(was) ~= "table" or abs(was.x - p.x) > 0.1 or abs(was.y - p.y) > 0.1)) then Hud.bBlinkObjective = 1; end
end

function Coop_Net_Water(from, text)
	if (g_CoopNetRole ~= 2) then return; end
	local w = Coop_NW_Words(text);
	local e = System:GetEntity(tonumber(w[1]) or 0);
	if (type(e) ~= "table" or type(e.Properties) ~= "table") then return; end
	e.currlevel = tonumber(w[2]) or 0;
	System:SetWaterVolumeOffset(e.Properties.WaterVolume, 0, 0, e.currlevel);
end

function Coop_Net_Lift(from, text)
	if (g_CoopNetRole ~= 2) then return; end
	local w = Coop_NW_Words(text);
	local e = System:GetEntity(tonumber(w[1]) or 0);
	if (type(e) ~= "table") then return; end
	e.Distance = tonumber(w[2]) or 0;
	if (w[3] == "1") then e.InUpPos = 1; else e.InUpPos = nil; end
	e.bActive = tonumber(w[4]) or 1;
end
