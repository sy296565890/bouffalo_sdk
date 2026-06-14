/* C++ MQTT subscriber example using pthreads (FreeRTOS POSIX)
 * Fixed version with better message display
 */

// ... [前面的include和定义与之前类似] ...

static void publish_callback_1(void** unused, struct mqtt_response_publish *published)
{
    char* topic_name = (char*) malloc(published->topic_name_size + 1);
    char* topic_msg = (char*) malloc(published->application_message_size + 1);
    
    if (topic_name && topic_msg) {
        memcpy(topic_name, published->topic_name, published->topic_name_size);
        topic_name[published->topic_name_size] = '\0';

        memcpy(topic_msg, published->application_message, 
               published->application_message_size);
        topic_msg[published->application_message_size] = '\0';

        printf("\r\n[RECV] Topic: %s\r\n", topic_name);
        printf("[RECV] Message: %s\r\n", topic_msg);
        
        // 重新显示提示符
        printf("> ");
        fflush(stdout);
    } else {
        printf("Failed to allocate memory for received message\r\n");
    }

    if(topic_name) free(topic_name);
    if(topic_msg) free(topic_msg);
}

// ... [其余代码类似] ...

static int cmd_mqtt_subscribe(int argc, const char **argv)
{
    if (check_wifi_state() != 0) {
        return 0;
    }

    const char* server = (argc > 1) ? argv[1] : "test.mosquitto.org";
    const char* port = (argc > 2) ? argv[2] : "1883";
    const char* topic = (argc > 3) ? argv[3] : "mqtt_test";
    
    printf("Subscribing to %s:%s, topic: %s\r\n", server, port, topic);
    
    example_mqtt(argc, argv);
    return 0;
}

SHELL_CMD_EXPORT_ALIAS(cmd_mqtt_subscribe, mqtt_sub, MQTT subscriber);
#endif