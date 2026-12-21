CREATE OR REPLACE PROCEDURE MYLIB.P1 (IN P_ID INTEGER, OUT P_N INTEGER)
LANGUAGE SQL
SPECIFIC MYLIB.P1
MODIFIES SQL DATA
BEGIN
    DECLARE V_N INTEGER DEFAULT 0;
    DECLARE V_M VARCHAR(10);
    DECLARE CONTINUE HANDLER FOR SQLEXCEPTION
        SET V_N = -1;
    IF P_ID > 1 THEN
        SET V_N = 1;
    ELSEIF P_ID = 0 THEN
        SET V_N = 2;
    ELSE
        SET V_N = 3;
    END IF;
    L1: LOOP
        SET V_N = V_N + 1;
        IF V_N > 10 THEN
            LEAVE L1;
        END IF;
    END LOOP L1;
    WHILE V_N < 20 DO
        SET V_N = V_N + 1;
    END WHILE;
    REPEAT
        SET V_N = V_N + 1;
    UNTIL V_N > 30
    END REPEAT;
    CASE
        WHEN V_N = 1 THEN
            SET V_M = 'a';
        ELSE
            SET V_M = 'b';
    END CASE;
    SELECT COUNT(*)
    INTO P_N
    FROM MYLIB.T
    WHERE ID = P_ID
      AND X = 1;
    CALL MYLIB.P2(V_N);
END
