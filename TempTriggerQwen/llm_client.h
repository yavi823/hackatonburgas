#ifndef LLM_CLIENT_H
#define LLM_CLIENT_H

/* Configures the Qwen client and creates the initial server-side chat session. */
bool llm_client_init(const char *host, const char *share_token, unsigned int max_tokens);

/* Sends a prompt to the active chat (creating one if needed) and prints the reply. */
bool llm_client_send_prompt(const char *prompt);

#endif  // LLM_CLIENT_H
