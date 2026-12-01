local beaconNames = {"Beacon West", "Beacon North", "Beacon East"}
local character
local remaining = {}

return {
    start = function()
        character = World.find("Character")
        table.clear(remaining)
        for _, name in beaconNames do
            local beacon = World.find(name)
            if beacon then
                table.insert(remaining, beacon)
            end
        end
        if #remaining > 0 then
            print("Beacon Run. Collect the " .. #remaining .. " remaining beacons.")
        end
    end,

    update = function(self)
        local direction = Input.cameraMove(Input.axis("MoveForward"), Input.axis("MoveRight"))
        local moving = vector.magnitude(direction) > 0.01
        local sprinting = moving and Input.down("Sprint")

        Physics.moveCharacter(self, direction, sprinting)
        if moving then
            World.face(self, direction)
        end
        if Input.pressed("Jump") and Physics.jump(self) then
            Audio.play2D("res://audio/jump.wav")
        end

        if World.isValid(character) then
            local clip = if sprinting then "Sprint" elseif moving then "Run" else "Idle"
            Animation.play(character, clip, 0.18, true, 1)
        end
    end,

    fixedUpdate = function(self)
        local position = World.getWorldPosition(self)
        for index = #remaining, 1, -1 do
            local beacon = remaining[index]
            if not World.isValid(beacon) then
                table.remove(remaining, index)
                continue
            end
            local delta = World.getWorldPosition(beacon) - position
            if vector.magnitude(delta) < 1.65 then
                World.destroy(beacon)
                table.remove(remaining, index)
                if #remaining == 0 then
                    Audio.play2D("res://audio/pickup.wav", 1)
                    print("Beacon Run complete!")
                else
                    Audio.play2D("res://audio/pickup.wav", 0.7)
                    print(#remaining .. " beacons remaining")
                end
            end
        end
    end,
}
