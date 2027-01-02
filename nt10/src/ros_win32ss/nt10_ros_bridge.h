#ifndef NT10_ROS_BRIDGE_H
#define NT10_ROS_BRIDGE_H
/* Shared bridge API between NT10 win32k and the linked ReactOS win32ss. */
typedef struct {
    int width;
    int height;
    int left;
    int top;
    int advance;
    int pitch;
    int ascender;
    const unsigned char *buffer;
} nt10_ros_ft_glyph_t;
unsigned int nt10_ros_win32ss_bridge_init(void);
unsigned int nt10_ros_win32ss_bridge_status(void);
unsigned int nt10_ros_win32ss_bridge_calls(void);
int nt10_ros_win32ss_eng_muldiv(int a, int b, int c);
int nt10_ros_win32ss_ft_glyph(unsigned int codepoint, int pixel_size,
                              nt10_ros_ft_glyph_t *out);
#endif
