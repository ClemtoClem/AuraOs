#include "shell/register_command.hpp"

// Renvoyer les informations de position et des boutons de la souris
// MouseEvent { x:int, y:int, left_down:bool, middle_down:bool, right_down:bool, x1_down:bool, x2_down:bool, wheel_x:int, wheel_y:int }
// mouse.get_info(optional<id:int|name:string|{id:int|name:string}>) -> {String}
// mouse.get_state(optional<id:int|name:string|{id:int|name:string}>) -> {MouseEvent}
// mouse.get_position(optional<id:int|name:string|{id:int|name:string}>) -> {x:int, y:int}
// mouse.is_left_button_down(optional<id:int|name:string|{id:int|name:string}>) -> bool
// mouse.is_right_button_down(optional<id:int|name:string|{id:int|name:string}>) -> bool
// mouse.is_middle_button_down(optional<id:int|name:string|{id:int|name:string}>) -> bool
// mouse.is_x1_button_down(optional<id:int|name:string|{id:int|name:string}>) -> bool
// mouse.is_x2_button_down(optional<id:int|name:string|{id:int|name:string}>) -> bool