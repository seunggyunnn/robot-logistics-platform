# Acquisition time and calibrated frame. Never use an invalid pose.
std_msgs/Header header
bool block_detected
string color
bool block_in_pick_zone
bool block_position_valid
geometry_msgs/Point block_position
bool dock_pose_valid
geometry_msgs/Pose dock_pose
bool dock_aligned
bool robot_stopped
